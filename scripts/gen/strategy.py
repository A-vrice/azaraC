# azaraC - scripts/gen/strategy.py
# Lookup strategy selector (shared by gen_definitions.py).

def key_type(keys: list) -> str:
    mx = max(keys) if keys else 0
    if mx > 0xFFFFFFFF: return "uint64_t"
    if mx > 0xFFFF:     return "uint32_t"
    if mx > 0xFF:       return "uint16_t"
    return "uint8_t"

def choose(keys: list) -> str:
    """
    switch        : n <= 10
    array         : fill_ratio >= 0.6 AND keys are contiguous (no gaps) AND max key <= 0xFFFF
    binary_search : otherwise (sparse, large keys)
    """
    if not keys: return "switch"
    n  = len(keys)
    mn, mx = min(keys), max(keys)
    span = mx - mn + 1
    fill = n / span if span > 0 else 1.0
    if mx > 0xFFFF:   return "binary_search"
    if n <= 10:       return "switch"
    # キー型の全範囲を使う連続表では SIZE 自体がキー型に入らない。
    # 上端だけに触れる途中開始の表は、描画側が折り返さない境界式を選ぶ。
    if mn == 0 and n == mx + 1 and mx in (0xFF, 0xFFFF):
        return "binary_search"
    # array indexes by `id - BASE`: a gap in the key range would silently shift every later entry (wrong labels), so require contiguity.
    if fill >= 0.6 and span == n: return "array"
    return "binary_search"

def uint_type(limit: int) -> str:
    """Narrowest unsigned type that holds `limit`."""
    if limit <= 0xFF:   return "uint8_t"
    if limit <= 0xFFFF: return "uint16_t"
    return "uint32_t"

# Index of the "no parent" row: a table may use 0..254 as parent indices.
PARENT_NONE = 0xFF

def _split_offsets(text: bytes) -> list:
    """Split points that keep both halves valid UTF-8 (never inside a char)."""
    return [k for k in range(1, len(text)) if text[k] & 0xC0 != 0x80]


def _count_parts(texts, splits_by_text, reverse):
    """Count proper prefixes or suffixes exactly without materializing them.

    Group ids are rebuilt one byte depth at a time. The temporary edge map only
    covers the current depth, so long distinct labels cost time proportional to
    their input bytes rather than copies of every prefix and suffix.
    """
    from array import array

    total = sum(len(splits) for splits in splits_by_text)
    flat_counts = array("I", [0]) * total
    seqs = []
    needed_positions = []
    offsets = []
    offset = 0
    for text, splits in zip(texts, splits_by_text):
        seqs.append(text[::-1] if reverse else text)
        if reverse:
            positions = array("I", (len(text) - split for split in reversed(splits)))
        else:
            positions = splits
        needed_positions.append(positions)
        offsets.append(offset)
        offset += len(splits)

    active = [i for i, text in enumerate(texts) if len(text) > 1]
    group_ids = [0] * len(texts)
    position_indexes = [0] * len(texts)
    max_len = max((len(text) for text in texts), default=0)
    for depth in range(1, max_len):
        edge_to_group = {}
        group_counts = []
        next_active = []
        for i in active:
            seq = seqs[i]
            if len(seq) <= depth:
                continue
            edge_key = (group_ids[i] << 8) | seq[depth - 1]
            group_id = edge_to_group.get(edge_key)
            if group_id is None:
                group_id = len(group_counts) + 1
                edge_to_group[edge_key] = group_id
                group_counts.append(0)
            group_counts[group_id - 1] += 1
            group_ids[i] = group_id
            next_active.append(i)

        for i in next_active:
            position_index = position_indexes[i]
            positions = needed_positions[i]
            if position_index < len(positions) and positions[position_index] == depth:
                ordinal = len(splits_by_text[i]) - 1 - position_index if reverse else position_index
                flat_counts[offsets[i] + ordinal] = group_counts[group_ids[i] - 1]
                position_indexes[i] += 1

        active = next_active
        if not active:
            break
    return flat_counts


def factor_parents(labels: dict, min_len: int = 4,
                   min_uses = (4, 8, 16, 32, 64), max_parents: int = 0xFF):
    """Split labels into a child and a shared parent name (issue #35).

    Target-area and local-government labels repeat the region they belong to — "Sapporo City, Hokkaido Prefecture", "北海道札幌市" — so the table pays for "Hokkaido Prefecture" once per city.
    Storing each repeated part once and joining it at lookup time is what this returns.

    A parent is any prefix or suffix of at least `min_len` bytes shared by at least `min_uses` labels of the table.
    Each label takes the longest such part (the child may be as short as one byte — "0 hPa" splits into "0" + " hPa").
    `min_uses` is swept because the two costs pull in opposite directions: a long part is worth more per label but is shared by fewer of them, so the parent table's own bytes are amortised over less.
    The cheapest candidate wins.

    One direction is kept per table (majority wins): the join is then a compile-time constant, and the entry needs a parent index but no order bit.
    The labels of the losing direction stay uncompressed.

    Returns None when nothing beats the plain pool, else:
      children : {key: child string}      - the pool the entries point into
      parents  : [parent string, ...]     - emitted once each
      sel      : {key: parent index | None}
      order    : 'pre'  -> label == parent + child
                 'post' -> label == child + parent
    """
    keys = sorted(labels)
    labels = {k: labels[k] for k in keys}   # canonical order: the sweep's tie-breaking is order-sensitive
    texts = [labels[k].encode('utf-8') for k in keys]
    baseline = sum(len(t) + 1 for t in texts)
    splits_by_text = [_split_offsets(t) for t in texts]

    # Count exact prefixes/suffixes byte depth by byte depth instead of
    # repeatedly copying every candidate slice.
    prefix_counts = _count_parts(texts, splits_by_text, reverse=False)
    suffix_counts = _count_parts(texts, splits_by_text, reverse=True)

    best = None
    for uses_min in min_uses:
        cand_of = {}
        flat_index = 0
        for i, splits in enumerate(splits_by_text):
            best_i = None
            text_len = len(texts[i])
            for split in splits:
                prefix_uses = prefix_counts[flat_index]
                suffix_uses = suffix_counts[flat_index]
                flat_index += 1
                for kind, part_len, uses in (
                    ('pre', split, prefix_uses),
                    ('post', text_len - split, suffix_uses),
                ):
                    if part_len < min_len or uses < uses_min:
                        continue
                    score = (part_len, uses)
                    if best_i is None or score > best_i[0]:
                        best_i = (score, kind, split)
            if best_i:
                cand_of[i] = best_i[1:]
        if not cand_of:
            continue
        counts = {}
        for kind, _ in cand_of.values():
            counts[kind] = counts.get(kind, 0) + 1
        order = max(sorted(counts), key=lambda k: counts[k])
        plan = {i: v for i, v in cand_of.items() if v[0] == order}
        planned_parents = {
            i: texts[i][:split] if kind == 'pre' else texts[i][split:]
            for i, (kind, split) in plan.items()
        }
        parents = sorted(set(planned_parents.values()))
        if len(parents) > max_parents:
            continue
        index = {p: i for i, p in enumerate(parents)}

        children = {}
        for i, key in enumerate(keys):
            if i not in plan:
                children[key] = texts[i]
                continue
            kind, split = plan[i]
            children[key] = texts[i][split:] if kind == 'pre' else texts[i][:split]
        children_bytes = sum(len(c) + 1 for c in children.values())
        parent_bytes = sum(len(p) + 1 for p in parents)
        # The parent index costs one byte per row: every emitted AVR row shape ({kt} id + parent + offset / offset + parent / offset + grand) has no length field to shrink instead (AVR-GCC byte-aligns the structs; see test/bench/avr/measure_tables.py SCALARS).
        rows_extra = len(keys)
        cost = children_bytes + parent_bytes + rows_extra
        if cost >= baseline:
            continue
        if best is None or cost < best[0]:
            best = (cost, order, [p.decode('utf-8') for p in parents],
                    {k: (index[planned_parents[i]] if i in plan else None) for i, k in enumerate(keys)},
                    {k: v.decode('utf-8') for k, v in children.items()})
    if best is None:
        return None
    _, order, parents, sel, children = best
    return {'children': children, 'parents': parents, 'sel': sel, 'order': order}
