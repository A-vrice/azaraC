# azaraC - scripts/gen/definition_json.py
# update-definitions の信頼境界を跨ぐ JSON のスキーマ検証。
#
# JSON は generate ジョブ（azarashi = 信頼外コードを実行）から validate ジョブ
# （trusted checkout）へ渡す唯一の入力。ここで構造・型・数値範囲・文字集合・
# 長さを固定し、C++ へ展開される識別子・整数・文字列リテラルがJSONのデータ
# だけから来るようにする。

import json
import re
import unicodedata

FORMAT = "azarac-definitions-json"
FORMAT_VERSION = 1

# 現行 0.17.1 の JSON は約 0.78 MiB、139 表 / 16,057 行 / 最長ラベル 769 B。
# 上限は現行のおおむね 2 倍程度に抑え、異常な展開やメモリ消費を防ぐ。
MAX_JSON_BYTES = 2 * 1024 * 1024
MAX_TABLES = 256
MAX_ENTRIES_PER_TABLE = 4096
MAX_TOTAL_ENTRIES = 32768
MAX_VALUE_BYTES = 2048
MAX_UNDEFINED_BYTES = 256
MAX_TOTAL_VALUE_BYTES = 1024 * 1024
# 生成ヘッダのプールオフセットは uint16_t。圧縮で下がる場合もあるが、信頼境界では
# 描画側の圧縮結果に依存せず、元ラベル総量で保守的に制限する。
MAX_TABLE_POOL_BYTES = 0xFFFF
MAX_MODULE_CHARS = 128
MAX_NAME_CHARS = 96
MAX_VERSION_CHARS = 64
MAX_KEY = 0xFFFFFFFFFFFFFFFF

VERSION_RE = re.compile(
    r"[0-9]+(?:\.[0-9]+)*"
    r"(?:(?:a|b|rc)[0-9]+)?"
    r"(?:\.post[0-9]+)?"
    r"(?:\.dev[0-9]+)?"
    r"(?:\+[A-Za-z0-9]+(?:[.-][A-Za-z0-9]+)*)?\Z"
)
MODULE_RE = re.compile(r"azarashi\.definitions(?:\.[a-z0-9_]+)+\Z")
NAME_RE = re.compile(r"qzss_[a-z0-9_]+\Z")


class DefinitionJsonError(ValueError):
    pass


def _fail(path, message):
    raise DefinitionJsonError(f"{path}: {message}")


def _type_name(value):
    return type(value).__name__


def _object_without_duplicates(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise DefinitionJsonError(f"duplicate JSON object key: {key!r}")
        result[key] = value
    return result


def _reject_json_constant(value):
    raise DefinitionJsonError(f"non-finite JSON number is not allowed: {value}")


def decode_definition_json(raw):
    """Decode bytes as JSON, rejecting duplicate object keys and huge inputs."""
    if len(raw) > MAX_JSON_BYTES:
        raise DefinitionJsonError(
            f"JSON is too large: {len(raw)} bytes (limit {MAX_JSON_BYTES})"
        )
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise DefinitionJsonError(f"JSON is not valid UTF-8: {exc}") from exc
    try:
        return json.loads(
            text,
            object_pairs_hook=_object_without_duplicates,
            parse_constant=_reject_json_constant,
        )
    except DefinitionJsonError:
        raise
    except (json.JSONDecodeError, RecursionError, ValueError) as exc:
        raise DefinitionJsonError(f"invalid JSON: {exc}") from exc


def validate_text(value, path, max_bytes):
    if not isinstance(value, str):
        _fail(path, f"expected string, got {_type_name(value)}")
    encoded = value.encode("utf-8")
    if len(encoded) > max_bytes:
        _fail(path, f"string is too long: {len(encoded)} bytes (limit {max_bytes})")
    for index, char in enumerate(value):
        if char == "\n":
            continue
        category = unicodedata.category(char)
        if category[0] in ("L", "M", "N", "P", "S") or category == "Zs":
            continue
        _fail(
            f"{path}[{index}]",
            f"unexpected character U+{ord(char):04X} (category {category})",
        )


def validate_version(version, path="azarashi_version"):
    if not isinstance(version, str):
        _fail(path, f"expected string, got {_type_name(version)}")
    if len(version) > MAX_VERSION_CHARS:
        _fail(path, f"version is too long: {len(version)} characters")
    if not VERSION_RE.fullmatch(version):
        _fail(path, f"unexpected version format: {version!r}")


def _validate_exact_keys(obj, expected, path):
    keys = set(obj)
    missing = sorted(expected - keys)
    extra = sorted(keys - expected)
    if missing:
        _fail(path, f"missing keys: {', '.join(missing)}")
    if extra:
        _fail(path, f"unexpected keys: {', '.join(extra)}")


def validate_definition_data(data):
    """Validate the complete definition-data document.

    The schema is intentionally closed: every object must contain exactly its
    expected keys, labels are strings, and keys are unsigned 64-bit integers.
    """
    if not isinstance(data, dict):
        _fail("$", f"expected object, got {_type_name(data)}")
    _validate_exact_keys(
        data, {"format", "format_version", "azarashi_version", "tables"}, "$"
    )
    if data["format"] != FORMAT:
        _fail("$.format", f"expected {FORMAT!r}")
    if data["format_version"] != FORMAT_VERSION or isinstance(data["format_version"], bool):
        _fail("$.format_version", f"expected integer {FORMAT_VERSION}")
    validate_version(data["azarashi_version"], "$.azarashi_version")

    tables = data["tables"]
    if not isinstance(tables, list):
        _fail("$.tables", f"expected array, got {_type_name(tables)}")
    if not 1 <= len(tables) <= MAX_TABLES:
        _fail("$.tables", f"expected 1..{MAX_TABLES} tables, got {len(tables)}")

    seen_names = set()
    total_entries = 0
    total_value_bytes = 0
    for table_index, table in enumerate(tables):
        tpath = f"$.tables[{table_index}]"
        if not isinstance(table, dict):
            _fail(tpath, f"expected object, got {_type_name(table)}")
        _validate_exact_keys(table, {"module", "name", "undefined", "entries"}, tpath)

        module = table["module"]
        if not isinstance(module, str):
            _fail(f"{tpath}.module", f"expected string, got {_type_name(module)}")
        if len(module) > MAX_MODULE_CHARS:
            _fail(f"{tpath}.module", f"module name is too long: {len(module)} characters")
        if not MODULE_RE.fullmatch(module):
            _fail(f"{tpath}.module", f"unexpected module name: {module!r}")

        name = table["name"]
        if not isinstance(name, str):
            _fail(f"{tpath}.name", f"expected string, got {_type_name(name)}")
        if len(name) > MAX_NAME_CHARS:
            _fail(f"{tpath}.name", f"table name is too long: {len(name)} characters")
        if not NAME_RE.fullmatch(name):
            _fail(f"{tpath}.name", f"unexpected table name: {name!r}")
        if name in seen_names:
            _fail(f"{tpath}.name", f"duplicate table name: {name!r}")
        seen_names.add(name)

        undefined = table["undefined"]
        if undefined is not None:
            validate_text(undefined, f"{tpath}.undefined", MAX_UNDEFINED_BYTES)

        entries = table["entries"]
        if not isinstance(entries, list):
            _fail(f"{tpath}.entries", f"expected array, got {_type_name(entries)}")
        if len(entries) > MAX_ENTRIES_PER_TABLE:
            _fail(
                f"{tpath}.entries",
                f"too many entries: {len(entries)} (limit {MAX_ENTRIES_PER_TABLE})",
            )
        total_entries += len(entries)
        if total_entries > MAX_TOTAL_ENTRIES:
            _fail(
                f"{tpath}.entries",
                f"too many total entries: {total_entries} (limit {MAX_TOTAL_ENTRIES})",
            )

        seen_keys = set()
        table_pool_bytes = 0
        for entry_index, entry in enumerate(entries):
            epath = f"{tpath}.entries[{entry_index}]"
            if not isinstance(entry, dict):
                _fail(epath, f"expected object, got {_type_name(entry)}")
            _validate_exact_keys(entry, {"key", "value"}, epath)

            key = entry["key"]
            if not isinstance(key, int) or isinstance(key, bool):
                _fail(f"{epath}.key", f"expected integer, got {_type_name(key)}")
            if not 0 <= key <= MAX_KEY:
                _fail(f"{epath}.key", f"outside unsigned 64-bit range: {key}")
            if key in seen_keys:
                _fail(f"{epath}.key", f"duplicate entry key: {key}")
            seen_keys.add(key)

            value = entry["value"]
            validate_text(value, f"{epath}.value", MAX_VALUE_BYTES)
            value_bytes = len(value.encode("utf-8"))
            total_value_bytes += value_bytes
            if total_value_bytes > MAX_TOTAL_VALUE_BYTES:
                _fail(
                    f"{epath}.value",
                    "total label size exceeds "
                    f"{MAX_TOTAL_VALUE_BYTES} bytes",
                )
            table_pool_bytes += value_bytes + 1
            if table_pool_bytes > MAX_TABLE_POOL_BYTES:
                _fail(
                    f"{epath}.value",
                    "table label pool exceeds "
                    f"{MAX_TABLE_POOL_BYTES} bytes",
                )


def canonical_json(data):
    text = json.dumps(data, ensure_ascii=False, separators=(",", ":"), sort_keys=True) + "\n"
    encoded = text.encode("utf-8")
    if len(encoded) > MAX_JSON_BYTES:
        raise DefinitionJsonError(
            f"canonical JSON is too large: {len(encoded)} bytes (limit {MAX_JSON_BYTES})"
        )
    return text
