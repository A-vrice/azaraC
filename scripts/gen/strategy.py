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


_ROLLING_MASK = (1 << 64) - 1


def _mix64(value):
    value &= _ROLLING_MASK
    value = ((value ^ (value >> 30)) * 0xBF58476D1CE4E5B9) & _ROLLING_MASK
    value = ((value ^ (value >> 27)) * 0x94D049BB133111EB) & _ROLLING_MASK
    return value ^ (value >> 31)


def _rolling_hashes(seq):
    hashes = [0] * (len(seq) + 1)
    value = 0
    for index, byte in enumerate(seq, 1):
        value = ((value * 257) + byte) & _ROLLING_MASK
        hashes[index] = value
    return hashes


def _part_key(hash_value, length):
    return _mix64(hash_value ^ _mix64(length + 0x9E3779B97F4A7C15))


def _count_parts(texts, splits_by_text, reverse):
    """Count proper prefixes or suffixes without materializing them.

    The count only chooses compression candidates. Parent/child bytes are
    reconstructed from the original labels after selection, so even a hash
    collision cannot change the label content that is rendered.
    """
    import bisect
    from array import array

    keys = array("Q")
    for text, splits in zip(texts, splits_by_text):
        seq = text[::-1] if reverse else text
        hashes = _rolling_hashes(seq)
        for split in splits:
            part_len = len(text) - split if reverse else split
            keys.append(_part_key(hashes[part_len], part_len))

    ordered = sorted(keys)
    del keys
    counts = array("I")
    for text, splits in zip(texts, splits_by_text):
        seq = text[::-1] if reverse else text
        hashes = _rolling_hashes(seq)
        for split in splits:
            part_len = len(text) - split if reverse else split
            key = _part_key(hashes[part_len], part_len)
            counts.append(
                bisect.bisect_right(ordered, key) - bisect.bisect_left(ordered, key)
            )
    return counts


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

    # Counting hashes and sorting them keeps the distinct-label worst case
    # linear-ish in the input instead of repeatedly copying every prefix/suffix.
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
