#!/usr/bin/env python3
# azaraC - scripts/gen/gen_definitions.py
# azarashi（現在の環境にインストール済み）から src/definition/*.h を生成する。
# 使い方: pip install azarashi==<version>; python scripts/gen/gen_definitions.py [--out-dir src/definition]
# update-definitions 用の分割経路: --dump-json で抽出だけ、--from-json で検証済み JSON から描画だけを行う。

import argparse
import importlib
import os
import pkgutil
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
from definition_json import (
    FORMAT,
    FORMAT_VERSION,
    MAX_JSON_BYTES,
    canonical_json,
    decode_definition_json,
    validate_definition_data,
)
from strategy import PARENT_NONE, choose, factor_parents, key_type

# 生成ヘッダが準拠する仕様の版数。azarashi の版とは独立に、レビュアーが
# 「どの仕様に追随した更新か」を git diff だけで判断できるようにする（H1/M8）。
# 仕様を改訂したらここを更新する（生成ヘッダにも同じ行が出る）。
SPEC_BASELINE = "IS-QZSS-DCR-017 / IS-QZSS-DCX-004 Rev.004 / EWSS CAMF Issue 1.2"

GUARD_MAP = {
    "qzss_dcr_jma_eew_forecast_region": "AZARAC_ENABLE_EEW",
    "qzss_dcr_jma_epicenter_and_hypocenter": "(AZARAC_ENABLE_EEW || AZARAC_ENABLE_HYPOCENTER)",
    "qzss_dcr_jma_seismic_intensity_lower_limit": "AZARAC_ENABLE_EEW",
    "qzss_dcr_jma_seismic_intensity_upper_limit": "AZARAC_ENABLE_EEW",
    "qzss_dcr_jma_long_period_ground_motion_lower_limit": "AZARAC_ENABLE_EEW",
    "qzss_dcr_jma_long_period_ground_motion_upper_limit": "AZARAC_ENABLE_EEW",
    "qzss_dcr_jma_seismic_intensity": "AZARAC_ENABLE_SEISMIC",
    "qzss_dcr_jma_prefecture": "(AZARAC_ENABLE_SEISMIC || AZARAC_ENABLE_DCX_CAMF)",
    "qzss_dcr_jma_information_serial_code": "AZARAC_ENABLE_NANKAI",
    "qzss_dcr_jma_tsunami_forecast_region": "AZARAC_ENABLE_TSUNAMI",
    "qzss_dcr_jma_tsunami_height": "AZARAC_ENABLE_TSUNAMI",
    "qzss_dcr_jma_tsunami_warning_code": "AZARAC_ENABLE_TSUNAMI",
    "qzss_dcr_jma_northwest_pacific_tsunami_height_en": "AZARAC_ENABLE_NW_PAC_TSUNAMI",
    "qzss_dcr_jma_coastal_region_en": "AZARAC_ENABLE_NW_PAC_TSUNAMI",
    "qzss_dcr_jma_tsunamigenic_potential_en": "AZARAC_ENABLE_NW_PAC_TSUNAMI",
    "qzss_dcr_jma_volcanic_warning_code": "AZARAC_ENABLE_VOLCANO",
    "qzss_dcr_jma_volcano_name": "(AZARAC_ENABLE_VOLCANO || AZARAC_ENABLE_ASH_FALL)",
    "qzss_dcr_jma_ash_fall_warning_code": "AZARAC_ENABLE_ASH_FALL",
    "qzss_dcr_jma_local_government": "(AZARAC_ENABLE_VOLCANO || AZARAC_ENABLE_ASH_FALL)",
    "qzss_dcr_jma_weather_forecast_region": "AZARAC_ENABLE_WEATHER",
    "qzss_dcr_jma_weather_related_disaster_sub_category": "AZARAC_ENABLE_WEATHER",
    "qzss_dcr_jma_weather_warning_state": "AZARAC_ENABLE_WEATHER",
    "qzss_dcr_jma_flood_forecast_region": "AZARAC_ENABLE_FLOOD",
    "qzss_dcr_jma_flood_warning_level": "AZARAC_ENABLE_FLOOD",
    "qzss_dcr_jma_typhoon_intensity_category": "AZARAC_ENABLE_TYPHOON",
    "qzss_dcr_jma_typhoon_reference_time_type": "AZARAC_ENABLE_TYPHOON",
    "qzss_dcr_jma_typhoon_scale_category": "AZARAC_ENABLE_TYPHOON",
    "qzss_dcr_jma_marine_forecast_region": "AZARAC_ENABLE_MARINE",
    "qzss_dcr_jma_marine_warning_code": "AZARAC_ENABLE_MARINE",
    "qzss_dcr_jma_notification_on_disaster_prevention": "(AZARAC_ENABLE_EEW || AZARAC_ENABLE_HYPOCENTER || AZARAC_TSUNAMI_NOTIFICATION_LABELS)",
    "qzss_dcx_camf_a1_message_type": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a2_country_region_name": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a3_provider_identifier": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a3_provider_identifier_australia": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a3_provider_identifier_fiji": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a3_provider_identifier_japan": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a3_provider_identifier_map": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a3_provider_identifier_thailand": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a4_hazard_category": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a4_hazard_definition": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a4_hazard_type": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a5_severity": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a6_hazard_onset_week": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a8_hazard_duration": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a9_type_of_library": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a10_library_version": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a11_international_library": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a11_international_library_b": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a11_japanese_library_en": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a11_japanese_library_ja": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_a17_type_of_specific_settings": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_c10_instruction_library_for_second_ellipse": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_c10_instruction_library_for_second_ellipse_code": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d1_magnitude_on_richter_scale": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d2_seismic_coefficient": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d3_azimuth_from_centre_of_main_ellipse_to_epicentre": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d4_vector_length_between_centre_of_main_ellipse_and_epicentre": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d5_wave_height": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d6_temperature_range": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d7_hurricane_category": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d8_wind_speed": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d9_rainfall_amounts": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d10_damage_category": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d11_tornado_probability": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d12_hail_scale": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d13_visibility": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d14_snow_depth": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d15_flood_severity": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d16_lightning_intensity": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d17_fog_level": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d18_drought_level": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d19_avalanche_warning_level": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d20_ash_fall_amount_and_impact": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d21_geomagnetic_scale": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d22_terrorism_threat_level": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d23_fire_risk_level": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d24_water_quality": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d25_uv_index": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d26_number_of_cases_per_100000_inhabitants": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d27_noise_range": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d28_air_quality_index": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d29_outage_estimated_duration": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d30_nuclear_event_scale": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d31_chemical_hazard_type": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d32_biohazard_level": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d33_biohazard_type": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d34_explosive_hazard_type": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d35_infection_type": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_d36_typhoon_category": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_ex9_target_area_code_en": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_camf_ex9_target_area_code_ja": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_ex1_target_area_code_en": "AZARAC_ENABLE_DCX_CAMF",
    "qzss_dcx_ex1_target_area_code_ja": "AZARAC_ENABLE_DCX_CAMF",

    # azarashi 0.17 で追加。JA 兄弟を持つ *_en テーブルはその兄弟のガードを引き継ぐ（category_guard_for 参照）ので、ここには JA 兄弟のないものだけを書く。
    "qzss_dcr_jma_ambiguity_of_activity_time_en": "(AZARAC_ENABLE_VOLCANO || AZARAC_ENABLE_ASH_FALL)",
    "qzss_dcr_jma_ash_fall_warning_type": "AZARAC_ENABLE_ASH_FALL",
    "qzss_dcr_jma_depth_of_hypocenter": (
        "(AZARAC_ENABLE_EEW || AZARAC_ENABLE_HYPOCENTER || AZARAC_ENABLE_NW_PAC_TSUNAMI)"),
    "qzss_dcr_jma_eew_magnitude": "AZARAC_ENABLE_EEW",
    "qzss_dcr_jma_expected_ash_fall_time": "AZARAC_ENABLE_ASH_FALL",
    "qzss_dcr_jma_hypocenter_magnitude": "(AZARAC_ENABLE_HYPOCENTER || AZARAC_ENABLE_NW_PAC_TSUNAMI)",
    "qzss_dcr_jma_typhoon_central_pressure": "AZARAC_ENABLE_TYPHOON",
    "qzss_dcr_jma_typhoon_elapsed_time_from_reference_time": "AZARAC_ENABLE_TYPHOON",
    "qzss_dcr_jma_typhoon_maximum_gust_wind_speed": "AZARAC_ENABLE_TYPHOON",
    "qzss_dcr_jma_typhoon_maximum_wind_speed": "AZARAC_ENABLE_TYPHOON",
    "qzss_dcr_jma_typhoon_number": "AZARAC_ENABLE_TYPHOON",
}

# 生成時に飛ばすモジュール/変数（手書き、またはスカラーでないもの）。コピー元モジュール名と生成変数名の両方で照合する。
SKIP_MODULES = {
    # hand-written: the lookup must stay std::optional (see developer-guide.md)
    "ublox_qzss_svid_prn_map",
    "svid_to_prn",
    "qzss_dcx_camf_a3_provider_identifier",
    # azaraC resolves no EX9 area code, so these tables have no consumer
    "qzss_dcx_camf_ex9_target_area_code_en",
    "qzss_dcx_camf_ex9_target_area_code_ja",
    "ex9_target_area_code_en",
    "ex9_target_area_code_ja",
    # not scalar-valued: a dict of tables, an empty table, and a NamedTuple
    "a3_provider_identifier_map",
    "a3_provider_identifier_undefined",
    "a11_library",
    # JSON v2 でラベルを消した／ガードが未定義／消費者が無い表（2026-10 時点で参照ゼロ）
    "qzss_dcr_message_type",
    "qzss_dcr_satellite_prn",
    "qzss_dcr_preamble",
    "qzss_dcx_camf_a11_international_library_code",
    # azarashi 0.17.1 が追加した表のうち azaraC に消費者が無いもの
    "qzss_dcx_camf_a11_international_library_b_code",     # IC-B-nn のコード名（JSON はコード名を出さない）
    "qzss_dcx_camf_c7_shift_of_second_ellipse_centre",    # azaraC は c7/c8/c9 を生値のみ出力
    "qzss_dcx_camf_c8_homothetic_factor_of_second_ellipse",
    "qzss_dcx_camf_c9_bearing_angle_of_second_ellipse",
    "qzss_dcx_ex2_evacuate_direction_type",               # azaraC は EX2 を head_to_area(0/1) の生値のみ出力
}

BASE_MOD = "azarashi.definitions"

# DCR/JMA の表に使う接頭辞。JMA の表は日本語が原文で、_en 対応表が無いものは日本語-only になる。
JA_FAMILY_PREFIX = "qzss_dcr_jma_"

def category_guard_for(varname):
    """Resolve the AZARAC_ENABLE_* guard for a table, with inheritance.

    An *_en / *_ja table holds the same data as the table it translates, so it must carry that table's category guard.
    Looking the name up verbatim (the old behaviour) left every translated table guarded only by AZARAC_LANG_EN, so `-DAZARAC_ENABLE_TSUNAMI=0` dropped the Japanese table from Flash while the English one stayed: the macro saved half of what it promises, and the JA and EN tables stopped covering the same codes.
    The comment on GUARD_MAP has always claimed the sibling inherits; this makes it true.

    The exact name still wins, because a few families (a11_japanese_library, ex1_target_area_code, ex9_target_area_code) exist only as _en/_ja and register the guard on those names with no base table to inherit from.
    """
    if varname in GUARD_MAP:
        return GUARD_MAP[varname]
    for suffix, sibling in (("_en", "_ja"), ("_ja", "_en")):
        if not varname.endswith(suffix):
            continue
        base = varname[: -len(suffix)]
        for candidate in (base, base + sibling):
            if candidate in GUARD_MAP:
                return GUARD_MAP[candidate]
    return None

# テーブルが azaraC 既存の C++ 変数名を再利用するモジュール: azarashi 0.17 が仕様プレフィックスを外してモジュールを移したので、その差分の名前。
NAME_OVERRIDE = {
    "preambles": "qzss_dcr_preamble",
    "message_types": "qzss_dcr_message_type",
    "svid_to_prn": "ublox_qzss_svid_prn_map",
    "message_type": "qzss_dcx_message_type",
}

def _prefix_for(modname):
    """The C++ namespace prefix azaraC's callers already use for a 0.17 module."""
    sub = modname.split(".")
    if sub[0] != "azarashi" or sub[1] != "definitions":
        raise ValueError(f"module outside {BASE_MOD}: {modname}")
    rest = sub[2:]
    if rest[:1] == ["camf"]:
        return "qzss_dcx_camf_"
    if rest[:2] == ["qzss", "dcr"]:
        return "qzss_dcr_jma_"
    if rest[:2] == ["qzss", "dcx"]:
        return "qzss_dcx_"
    if rest[:2] == ["qzss", "l1s"]:
        return "qzss_dcr_"
    if rest[:2] == ["qzss", "ubx"]:
        return "ublox_qzss_"
    raise ValueError(f"no variable-name prefix rule for module: {modname}")

def get_azarashi_version():
    from importlib.metadata import PackageNotFoundError, version

    try:
        return version("azarashi")
    except PackageNotFoundError:
        return "unknown"

def find_def_path():
    import azarashi.definitions as d
    return os.path.dirname(d.__file__)

def _raise_package_scan_error(modname):
    raise RuntimeError(f"failed to import definition package while scanning: {modname}")


def iter_definition_modules(base_path):
    """Every module under azarashi.definitions, at any depth."""
    # pkgutil.walk_packages は onerror なしだと ImportError を握り潰す。
    # 見えなくなった package を定義廃止と誤認しないよう、失敗は必ず生成エラーにする。
    for _, modname, _ in pkgutil.walk_packages(
        [base_path], BASE_MOD + ".", onerror=_raise_package_scan_error
    ):
        yield modname

def tables_of(modname):
    """(varname, entries) for each code table a module defines."""
    mod = importlib.import_module(modname)
    for attr in dir(mod):
        if attr.startswith("_") or attr in SKIP_MODULES or attr == "CodeTable":
            continue
        obj = getattr(mod, attr)
        if not isinstance(obj, dict):
            continue  # CodeTable is a dict; a dict of tables / a NamedTuple is not
        varname = NAME_OVERRIDE.get(attr, _prefix_for(modname) + attr)
        if varname.endswith("_value"):
            continue  # コード→物理量表。azaraC は生コード + ラベルしか出さない（消費者ゼロ）
        if varname in SKIP_MODULES:
            continue
        yield varname, obj

def extract_definitions():
    """azarashi から描画に必要なスカラーデータだけを JSON 形式へ写す。

    ラベル値は従来の描画器が行っていた `str()` 正規化をここで済ませる。
    これにより信頼境界を越える値は、整数キーと文字列ラベルだけになる。
    ルックアップ戦略（strategy.py）はここでは決めず、描画側がキー集合から選ぶ。
    """
    base_path = find_def_path()
    ver = get_azarashi_version()
    tables = []
    for modname in iter_definition_modules(base_path):
        try:
            for varname, obj in tables_of(modname):
                entries = []
                for key, value in obj.items():
                    if not isinstance(key, int) or isinstance(key, bool):
                        continue
                    if not isinstance(value, (str, int, float)):
                        continue
                    entries.append({"key": key, "value": str(value)})
                undefined = getattr(obj, "undefined", None)
                tables.append({
                    "module": modname,
                    "name": varname,
                    "undefined": None if undefined is None else str(undefined),
                    "entries": sorted(entries, key=lambda entry: entry["key"]),
                })
        # 途中失敗を欠損 JSON にしない。新版でモジュールや表そのものが無くなった場合は
        # iter_definition_modules / tables_of の結果に現れないだけなので、廃止と区別できる。
        except Exception as e:  # noqa: BLE001
            raise RuntimeError(f"failed to extract definitions from {modname}: {e}") from e
    tables.sort(key=lambda table: (table["module"], table["name"]))
    return {
        "format": FORMAT,
        "format_version": FORMAT_VERSION,
        "azarashi_version": ver,
        "tables": tables,
    }

def load_definition_data(path):
    with open(path, "rb") as source:
        raw = source.read(MAX_JSON_BYTES + 1)
    data = decode_definition_json(raw)
    validate_definition_data(data)
    return data

def render_rows(data):
    for table in data["tables"]:
        entries = {entry["key"]: entry["value"] for entry in table["entries"]}
        yield (
            table["module"],
            table["name"],
            entries,
            table["undefined"] is not None,
        )

def write_version_marker(ver):
    repo_root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    write_file(os.path.join(repo_root, ".azarashi-version"), ver + "\n")

def dump_definitions_json(path):
    data = extract_definitions()
    validate_definition_data(data)
    write_file(path, canonical_json(data))
    write_version_marker(data["azarashi_version"])
    entries = sum(len(table["entries"]) for table in data["tables"])
    print(
        f"Extracted {len(data['tables'])} tables / {entries} entries "
        f"(azarashi {data['azarashi_version']})"
    )

def escape(s):
    return (str(s).replace("\\", "\\\\")
                  .replace('"', '\\"')
                  .replace("\n", "\\n")
                  .replace("\r", ""))

def c_str_literal(s):
    """Return a C-string literal for const char* return type."""
    escaped = escape(s)
    return f'"{escaped}"'

# プール方式の AVR テーブルは、ラベルを NUL 区切りの 1 リテラルと {key, offset} 行で持つ:
# プールが各エントリの区切りになるので、長さは行ごとの 1 バイトではなくプール自身から取る（azarac_pgm_len）。
# 行ごとに同じ地域を繰り返すラベル（target_area_code、local_government — "Sapporo City, Hokkaido Prefecture"、"北海道札幌市"）は factor_parents（strategy.py）が子 + 共有親に分割する。
# 両半分を FlashString の共有 RAM バッファで連結するので SRAM は増えない。
# 素のレイアウトが既定のまま: 分割が実際にバイト数を減らすときだけそちらを選ぶ。

# テーブル行に入るプールオフセットは uint16_t。入力 JSON は圧縮前の大きさで
# 制限せず、描画後に実際に行へ入るオフセットだけをここで止める。
MAX_POOL_OFFSET = 0xFFFF

def _pool_decl(guard, name, strings, offset_limit=None):
    """NUL 区切りのプールリテラルと、各ラベルの {offset, len}。"""
    parts, offsets, cur = [], {}, 0
    for key, s in strings:
        if offset_limit is not None and cur > offset_limit:
            raise ValueError(f"{guard}_{name} pool offset {cur} exceeds uint16_t range")
        b = s.encode('utf-8')
        parts.append(escape(s) + "\\000")
        offsets[key] = (cur, len(b))
        cur += len(b) + 1
    return f'static const char AZARAC_PROGMEM {guard}_{name}[] = "{"".join(parts)}";', offsets

def _read(struct, field, ptr, ltype):
    """Flash アドレス `ptr` にある行から構造体フィールドを読む。"""
    fn = "azarac_read_byte" if ltype == "uint8_t" else "azarac_read_word"
    return f"{fn}({ptr}, offsetof({struct}, {field}))"

# 2 段目は各呼び出し箇所に分岐と 3 分割の連結も足すので、そのコード分（出荷プリセットで実測 1 箇所あたり AVR コード ~60-130 B）以上を節約できなければならない。
GRAND_MIN_GAIN = 128

def _grand_fragments(guard, parents):
    """テーブルの親プールに対する 2 段目の断片（不要なら None）。

    親名自体が部分を繰り返すことがある — " City, Aichi Prefecture" が延々と続くように — ので、親リストをもう一度分割する。
    これは親行あたり 1 バイト（grand インデックス）と小さな grand テーブルを要するので、両方を賄えるときだけ返す。
    戻り値は (decls, plan, pool_name)。
    """
    plan = factor_parents({i: s for i, s in enumerate(parents)})
    if not plan:
        return None
    saved = (sum(len(s.encode('utf-8')) + 1 for s in parents)
             - sum(len(v.encode('utf-8')) + 1 for v in plan["children"].values())
             - sum(len(g.encode('utf-8')) + 1 for g in plan["parents"]))
    if saved <= len(parents) + 2 * len(plan["parents"]) + GRAND_MIN_GAIN:
        return None
    ppool, poffs = _pool_decl(
        guard, "GRAND_POOL", list(enumerate(plan["parents"])), offset_limit=MAX_POOL_OFFSET
    )
    decls = [ppool,
             f"struct {guard}_GRAND_Entry {{ uint16_t offset; }};",
             f"static const {guard}_GRAND_Entry {guard}_GRAND_TABLE[] AZARAC_PROGMEM = {{",
             "\n".join(f'    {{{poffs[i][0]}u}},' for i in range(len(plan["parents"]))),
             "};"]
    return decls, plan, f"{guard}_GRAND_POOL"

def _fragment_section(guard, plan, positional, kt, ptr):
    """親/grand プール、その行構造体と行、および行の親インデックスをラベルの残りの断片へ解決するコード。

    どちらの段も単方向なので、断片順はテーブルごとに固定:
    ("parent", "literal") か ("literal", "parent")、grand がある場合は grand+parent+literal、 parent+grand+literal、literal+grand+parent、literal+parent+grand のいずれか。

    戻り値は (decls, setup, fragments, order2, order3)。`setup` は「親なし」ガードの
    後に出力する: pp/poff を読み、grand 段があれば続けて gi と goff を読む — その間に
    呼び出し側が「grand なし」ガードを挟む。
    """
    entry = f"{guard}_Entry"
    parent = f"{guard}_PARENT_Entry"
    grand = _grand_fragments(guard, plan["parents"])
    order2 = {"pre": ("parent", "literal"), "post": ("literal", "parent")}[plan["order"]]
    if grand:
        gdecls, gplan, gpool = grand
        # grand 段があるとき、親プールは断片の子（" City, "）を持ち、grand プールが残り（"Hokkaido Prefecture"）を持つ。
        middle = [gplan["children"][i] for i in range(len(plan["parents"]))]
        gsel = [(gplan["sel"][i] if gplan["sel"][i] is not None else PARENT_NONE)
                for i in range(len(plan["parents"]))]
        order3 = _shift(order2, gplan["order"])
    else:
        gdecls, gpool, gsel, middle, order3 = [], None, None, plan["parents"], None
    ppool, poffs = _pool_decl(
        guard, "PARENT_POOL", list(enumerate(middle)), offset_limit=MAX_POOL_OFFSET
    )
    if grand:
        decls = [ppool, *gdecls,
                 f"struct {parent} {{ uint16_t offset; uint8_t grand; }};",
                 f"static const {parent} {guard}_PARENT_TABLE[] AZARAC_PROGMEM = {{",
                 "\n".join(f'    {{{poffs[i][0]}u, {gsel[i]}u}},'
                            for i in range(len(plan["parents"]))),
                 "};"]
    else:
        decls = [ppool,
                 f"struct {parent} {{ uint16_t offset; }};",
                 f"static const {parent} {guard}_PARENT_TABLE[] AZARAC_PROGMEM = {{",
                 "\n".join(f'    {{{poffs[i][0]}u}},' for i in range(len(plan["parents"]))),
                 "};"]
    columns = ("uint16_t offset; uint8_t parent;" if positional
               else f"{kt} id; uint8_t parent; uint16_t offset;")
    decls.append(f"struct {entry} {{ {columns} }};")

    setup = [f"azarac_pgm_ptr pp = AZARAC_PGM_PTR({guard}_PARENT_TABLE) + static_cast<size_t>(pi) * sizeof({parent});",
             f"uint16_t poff = {_read(parent, 'offset', 'pp', 'uint16_t')};"]
    fragments = {"literal": f"AZARAC_PGM_PTR({guard}_POOL) + off",
                 "parent": f"AZARAC_PGM_PTR({guard}_PARENT_POOL) + poff"}
    if grand:
        fragments["grand"] = f"AZARAC_PGM_PTR({gpool}) + goff"
        setup += [f"uint8_t gi = {_read(parent, 'grand', 'pp', 'uint8_t')};",
                  f"azarac_pgm_ptr gp2 = AZARAC_PGM_PTR({guard}_GRAND_TABLE) + static_cast<size_t>(gi) * sizeof({guard}_GRAND_Entry);",
                  f"uint16_t goff = {_read(f'{guard}_GRAND_Entry', 'offset', 'gp2', 'uint16_t')};"]
    return decls, setup, fragments, order2, order3

def _shift(order2, outer):
    """2 断片の順序に grand 断片がどこで結合するか。"""
    if order2 == ("parent", "literal"):
        return (("grand", "parent", "literal") if outer == "pre"
                else ("parent", "grand", "literal"))
    return (("literal", "grand", "parent") if outer == "pre" else ("literal", "parent", "grand"))

def _join(fragments, order, ret):
    """断片順に対する連結式。"""
    if len(order) == 3:
        return f"azarac_pgm_join3({', '.join(fragments[t] for t in order)}){ret}"
    return f"azarac_pgm_join_z({', '.join(fragments[t] for t in order)}){ret}"

def _fragment_fetch(setup, fragments, order2, order3, plain, ret):
    """ラベルを返す取得行: ガード、続いて 2 分割または 3 分割の連結。"""
    lines = [f"if (pi == {PARENT_NONE}u) return {plain};", setup[0], setup[1]]
    if order3:
        # gi は親行から読むので、そのガードはこの読み出しの後に置く。
        lines += [setup[2],
                  f"if (gi == {PARENT_NONE}u) return {_join(fragments, order2, ret)};",
                  setup[3], setup[4],
                  f"return {_join(fragments, order3, ret)};"]
    else:
        lines += [f"return {_join(fragments, order2, ret)};"]
    return lines

def avr_label_storage(guard, kt, keys, entries, ptr, as_cstr=False):
    """キー索引付きラベルテーブルの AVR 格納。

    戻り値は (decls, fetch)。`decls` はプール、元が取れるときの共有断片プール、
    行構造体、行配列を依存順に持つ。`fetch` はポインタ `ptr` の行をラベルにして
    返す: std::string_view、または `as_cstr` なら同じバッファを NUL 終端の
    const char* として返す。
    """
    plan = factor_parents(entries)
    children = plan["children"] if plan else entries
    entry = f"{guard}_Entry"
    plain = (f"azarac_pgm_copy(AZARAC_PGM_PTR({guard}_POOL) + off)" if as_cstr
             else f"azarac_pgm_view_z(AZARAC_PGM_PTR({guard}_POOL) + off)")
    ret = ".data()" if as_cstr else ""
    pool, offs = _pool_decl(
        guard, "POOL", [(k, children[k]) for k in keys], offset_limit=MAX_POOL_OFFSET
    )
    decls = [pool]
    fetch = [f"uint16_t off = {_read(entry, 'offset', ptr, 'uint16_t')};"]
    if plan:
        sdecls, setup, fragments, order2, order3 = _fragment_section(guard, plan, False, kt, ptr)
        decls += sdecls
        rows = [f'    {{{k}u, {sel}u, {offs[k][0]}u}},'
                for k, sel in ((k, plan["sel"][k] if plan["sel"][k] is not None else PARENT_NONE)
                               for k in keys)]
        fetch += [f"uint8_t pi = {_read(entry, 'parent', ptr, 'uint8_t')};",
                  *_fragment_fetch(setup, fragments, order2, order3, plain, ret)]
    else:
        rows = [f'    {{{k}u, {offs[k][0]}u}},' for k in keys]
        decls += [f"struct {entry} {{ {kt} id; uint16_t offset; }};"]
        fetch += [f"return {plain};"]
    decls += [f"static const {entry} {guard}_TABLE[] AZARAC_PROGMEM = {{",
              "\n".join(rows),
              "};"]
    return decls, fetch

def avr_positional_label_storage(guard, table, ptr):
    """array 方式のテーブルの AVR 格納: 行は `id - BASE` で指すので id 列を持たない。
    `table[i]` がその id のラベル（None = その id は未定義）。
    戻り値は avr_label_storage と同じ (decls, fetch)。
    """
    labels = {i: v for i, v in enumerate(table) if v is not None}
    plan = factor_parents(labels)
    children = plan["children"] if plan else labels
    entry = f"{guard}_Entry"
    pool, offs = _pool_decl(
        guard, "POOL", [(i, children.get(i, "")) for i in range(len(table))],
        offset_limit=MAX_POOL_OFFSET,
    )
    decls = [pool]
    fetch = [f"uint16_t off = {_read(entry, 'offset', ptr, 'uint16_t')};"]
    if plan:
        sdecls, setup, fragments, order2, order3 = _fragment_section(guard, plan, True, None, ptr)
        decls += sdecls
        rows = [f'    {{{offs[i][0]}u, {sel}u}}'
                for i, sel in ((i, plan["sel"][i] if plan["sel"][i] is not None else PARENT_NONE)
                               for i in range(len(table)))]
        fetch += [f"uint8_t pi = {_read(entry, 'parent', ptr, 'uint8_t')};",
                  *_fragment_fetch(setup, fragments, order2, order3,
                                   f"azarac_pgm_view_z(AZARAC_PGM_PTR({guard}_POOL) + off)", "")]
    else:
        rows = [f'    {{{offs[i][0]}u}}' for i in range(len(table))]
        decls += [f"struct {entry} {{ uint16_t offset; }};"]
        fetch += [f"return azarac_pgm_view_z(AZARAC_PGM_PTR({guard}_POOL) + off);"]
    decls += [f"static const {entry} {guard}_TABLE[] AZARAC_PROGMEM = {{",
              ",\n".join(rows),
              "};"]
    return decls, fetch

def switch_labels(guard, entries, as_cstr, missing=None):
    """`switch` テーブルの case ごとのラベル格納（AVR 分岐のみ）。

    switch テーブルは case ごとに 1 リテラルを出すので、共有断片は行も親インデックスも
    長さも要らない: 断片のプールオフセットはその case 本体の中でコンパイル時定数に
    なる（またプール方式と違い、case ごとにどちら向きの連結でもよい）。戻り値は
    (pool_decl, cases) — 何も共有しないときプールは None、`missing` は None エントリが
    出力する式。

    case リテラルは関数ローカルの static ではなく名前空間スコープの配列にする:
    Arduino コアの LTO ビルド（`-flto -fno-fat-lto-objects`）では、GCC が inline 関数の
    ローカル static から `__section__` 属性を落とす（one-only シンボルだから）ため、
    ラベルは .rodata に落ちる — avr-libc のリンカスクリプトはそれを .data、つまり
    SRAM に置く。素の __attribute__((__section__)) const 配列で実測: LTO なしなら
    flash、LTO ありなら RAM。同じ属性を名前空間スコープの配列に付ければどちらでも残る。
    他は変わらない: case ごとに 1 配列なので宣言ごとのセクション（ひいては
    --gc-sections の粒度）は関数ローカル形式と同じまま。
    """
    plan = factor_parents(entries)
    decl, offsets = (None, {})
    if plan:
        decl, offsets = _pool_decl(guard, "PARENT_POOL", list(enumerate(plan["parents"])))
    decls = []
    cases = []
    for key in sorted(entries):
        value = entries[key]
        if value is None:
            cases.append(f"        case {key}: return {missing};")
            continue
        child = plan["children"][key] if plan else value
        sel = plan["sel"][key] if plan else None
        lit = c_str_literal(child)
        # case の key は uint8_t の id だが、任意の int でも妥当な名前にしておく。
        name = f"{guard}_C{key}" if key >= 0 else f"{guard}_Cm{-key}"
        decls.append(f"static const char AZARAC_PROGMEM {name}[] = {lit};")
        ptr = f"AZARAC_PGM_PTR({name})"
        if sel is None:
            expr = ("azarac_pgm_copy(%s)" % ptr if as_cstr
                    else f"azarac_pgm_view({ptr}, {len(child.encode('utf-8'))})")
        else:
            arg = f"AZARAC_PGM_PTR({guard}_PARENT_POOL) + {offsets[sel][0]}u"
            expr = (f"azarac_pgm_join_z({arg}, {ptr})" if plan["order"] == "pre"
                    else f"azarac_pgm_join_z({ptr}, {arg})")
            if as_cstr:
                expr += ".data()"
        cases.append(f"        case {key}: return {expr};")
    what = "\n".join(decls + ([decl] if decl else []))
    return (what or None), cases

def emit_switch(varname, entries, guard, kt):
    pool, avr_cases = switch_labels(guard, entries, as_cstr=True)
    avr_body = "\n".join(([pool] if pool else []) + [
        f"[[nodiscard]] inline const char* {varname}_lookup({kt} id) noexcept {{",
        "    switch (id) {",
        *avr_cases,
        "        default: return nullptr;",
        "    }",
        "}",
    ])
    # AVR/非AVR 同一テキスト: FlashString.h が非 AVR にも同一署名のアクセサを用意する。
    return avr_body


def emit_switch_optional(varname, entries, guard, kt):
    pool, avr_cases = switch_labels(guard, entries, as_cstr=False, missing="std::nullopt")
    avr_body = "\n".join(([pool] if pool else []) + [
        f"[[nodiscard]] inline std::optional<std::string_view> {varname}_lookup({kt} id) noexcept {{",
        "    switch (id) {",
        *avr_cases,
        "        default: return std::nullopt;",
        "    }",
        "}",
    ])
    # AVR/非AVR 同一テキスト: FlashString.h が非 AVR にも同一署名のアクセサを用意する。
    return avr_body


def _array_bound_check(guard, base, size):
    """AVR のキー型で折り返さない配列上限式。通常は従来テキストを保つ。"""
    if base + size > 0xFFFF:
        return f"id < {guard}_BASE || id - {guard}_BASE >= {guard}_SIZE"
    return f"id < {guard}_BASE || id >= {guard}_BASE + {guard}_SIZE"


def emit_array(varname, entries, guard, kt):
    keys = sorted(entries.keys())
    base, top = keys[0], keys[-1]
    table = [entries.get(i) for i in range(base, top + 1)]
    n = len(table)
    # AVR: string pool + offset table
    pool_parts = []
    offsets = []
    cur = 0
    for v in table:
        if v is not None:
            if cur > MAX_POOL_OFFSET:
                raise ValueError(f"{guard}_POOL pool offset {cur} exceeds uint16_t range")
            b = v.encode('utf-8')
            pool_parts.append(escape(v) + "\\000")
            offsets.append((cur, len(b)))
            cur += len(b) + 1
        else:
            pool_parts.append("\\000")
            offsets.append((0, 0))
            cur += 1
    pool_str = "".join(pool_parts)
    avr_body = "\n".join([
        f'static const char AZARAC_PROGMEM {guard}_POOL[] = "{pool_str}";',
        # copy 方式の lookup は各行の NUL で止まるので、行に必要なのは offset だけ。len フィールド（string_view 系テーブルのもの）は無駄になる。
        f"struct {guard}_Entry {{ uint16_t offset; }};",
        f"static const {guard}_Entry {guard}_TABLE[] AZARAC_PROGMEM = {{",
        ",\n".join(f"    {{{off}u}}" for off, _ in offsets),
        "};",
        f"[[nodiscard]] inline const char* {varname}_lookup({kt} id) noexcept {{",
        f"    if ({_array_bound_check(guard, base, n)}) return nullptr;",
        f"    azarac_pgm_ptr p = AZARAC_PGM_PTR({guard}_TABLE) + static_cast<size_t>(id - {base}u) * sizeof({guard}_Entry);",
        f"    uint16_t off = azarac_read_word(p, offsetof({guard}_Entry, offset));",
        f"    return azarac_pgm_copy(AZARAC_PGM_PTR({guard}_POOL) + off);",
        "}",
    ])
    return "\n".join([
        f"inline constexpr {kt} {guard}_BASE = {base};",
        f"inline constexpr {kt} {guard}_SIZE = {n};",
        avr_body,
    ])


def emit_array_optional(varname, entries, guard, kt):
    keys = sorted(entries.keys())
    base, top = keys[0], keys[-1]
    table = [entries.get(i) for i in range(base, top + 1)]
    n = len(table)
    decls, fetch = avr_positional_label_storage(guard, table, "p")
    avr_body = "\n".join(decls + [
        f"[[nodiscard]] inline std::optional<std::string_view> {varname}_lookup({kt} id) noexcept {{",
        f"    if ({_array_bound_check(guard, base, n)}) return std::nullopt;",
        f"    azarac_pgm_ptr p = AZARAC_PGM_PTR({guard}_TABLE) + static_cast<size_t>(id - {base}u) * sizeof({guard}_Entry);",
        *[f"    {line}" for line in fetch],
        "}",
    ])
    return "\n".join([
        f"inline constexpr {kt} {guard}_BASE = {base};",
        f"inline constexpr {kt} {guard}_SIZE = {n};",
        avr_body,
    ])


def emit_bsearch(varname, entries, guard, kt):
    keys = sorted(entries.keys())
    n = len(keys)
    idx_type = "uint8_t" if n <= 255 else ("uint16_t" if n <= 65535 else "uint32_t")
    # AVR: 文字列プール + id/offset/len エントリ + 手書き bsearch。id フィールドは切り詰めを避けるため key と同じ型（kt）にする。
    if kt == "uint8_t":
        read_id = f"static_cast<{kt}>(azarac_read_byte(ep, offsetof({guard}_Entry, id)))"
    elif kt == "uint16_t":
        read_id = f"azarac_read_word(ep, offsetof({guard}_Entry, id))"
    elif kt == "uint64_t":
        read_id = (
            f"(static_cast<uint64_t>(azarac_read_dword(ep, offsetof({guard}_Entry, id) + 4)) << 32)"
            f" | azarac_read_dword(ep, offsetof({guard}_Entry, id))")
    else:
        read_id = f"azarac_read_dword(ep, offsetof({guard}_Entry, id))"
    decls, fetch = avr_label_storage(guard, kt, keys, entries, "ep", as_cstr=True)
    avr_body = "\n".join(decls + [
        f"[[nodiscard]] inline const char* {varname}_lookup({kt} id) noexcept {{",
        f"    {idx_type} lo = 0, hi = {n};",
        "    while (lo < hi) {",
        f"        {idx_type} mid = static_cast<{idx_type}>(lo + (hi - lo) / 2);",
        f"        azarac_pgm_ptr ep = AZARAC_PGM_PTR({guard}_TABLE) + static_cast<size_t>(mid) * sizeof({guard}_Entry);",
        f"        {kt} eid = {read_id};",
        "        if (eid == id) {",
        *[f"            {line}" for line in fetch],
        "        }",
        f"        if (eid < id) lo = static_cast<{idx_type}>(mid + 1); else hi = mid;",
        "    }",
        "    return nullptr;",
        "}",
    ])
    # AVR/非AVR 同一テキスト: FlashString.h が非 AVR にも同一署名のアクセサを用意する。
    return avr_body


def emit_bsearch_optional(varname, entries, guard, kt):
    keys = sorted(entries.keys())
    n = len(keys)
    idx_type = "uint8_t" if n <= 255 else ("uint16_t" if n <= 65535 else "uint32_t")
    # AVR: 文字列プール + id/offset/len エントリ + 手書き bsearch。id フィールドは切り詰めを避けるため key と同じ型（kt）にする。
    if kt == "uint8_t":
        read_id = f"static_cast<{kt}>(azarac_read_byte(ep, offsetof({guard}_Entry, id)))"
    elif kt == "uint16_t":
        read_id = f"azarac_read_word(ep, offsetof({guard}_Entry, id))"
    elif kt == "uint64_t":
        read_id = (
            f"(static_cast<uint64_t>(azarac_read_dword(ep, offsetof({guard}_Entry, id) + 4)) << 32)"
            f" | azarac_read_dword(ep, offsetof({guard}_Entry, id))")
    else:
        read_id = f"azarac_read_dword(ep, offsetof({guard}_Entry, id))"
    decls, fetch = avr_label_storage(guard, kt, keys, entries, "ep")
    avr_body = "\n".join(decls + [
        f"[[nodiscard]] inline std::optional<std::string_view> {varname}_lookup({kt} id) noexcept {{",
        f"    {idx_type} lo = 0, hi = {n};",
        "    while (lo < hi) {",
        f"        {idx_type} mid = static_cast<{idx_type}>(lo + (hi - lo) / 2);",
        f"        azarac_pgm_ptr ep = AZARAC_PGM_PTR({guard}_TABLE) + static_cast<size_t>(mid) * sizeof({guard}_Entry);",
        f"        {kt} eid = {read_id};",
        "        if (eid == id) {",
        *[f"            {line}" for line in fetch],
        "        }",
        f"        if (eid < id) lo = static_cast<{idx_type}>(mid + 1); else hi = mid;",
        "    }",
        "    return std::nullopt;",
        "}",
    ])
    # AVR/非AVR 同一テキスト: FlashString.h が非 AVR にも同一署名のアクセサを用意する。
    return avr_body

def build_header(modname, varname, entries, ver, all_varnames, obj=None, use_optional_override=None):
    keys = [k for k in entries if isinstance(k, int)]
    if not keys: return None
    int_entries = {k: str(entries[k]) for k in keys if isinstance(entries[k], (str, int, float))}
    if not int_entries: return None
    guard = varname.upper()
    kt    = key_type(keys)
    strat = choose(keys)
    
    # optional を返すテーブル: オブジェクトの `undefined` 属性、または明示的な上書き指定による。
    use_optional = False
    if use_optional_override is not None:
        use_optional = use_optional_override
    elif obj is not None and hasattr(obj, 'undefined') and obj.undefined is not None:
        use_optional = True
    
    if use_optional:
        if   strat == "switch": body = emit_switch_optional(varname, int_entries, guard, kt)
        elif strat == "array":  body = emit_array_optional(varname, int_entries, guard, kt)
        else:                   body = emit_bsearch_optional(varname, int_entries, guard, kt)
    else:
        if   strat == "switch": body = emit_switch(varname, int_entries, guard, kt)
        elif strat == "array":  body = emit_array(varname, int_entries, guard, kt)
        else:                   body = emit_bsearch(varname, int_entries, guard, kt)

    category_guard = category_guard_for(varname)
    lang_guard = None
    if varname.endswith("_en"):
        # JA 対応表がある _en テーブルだけが言語版。
        # 単独の _en テーブル（CAMF テーブルのように仕様自体が英語）はそのデータの唯一の供給元なので、AZARAC_LANG_EN でガードするとライブラリ既定（LANG_JA=1 / LANG_EN=0）で nullopt スタブにコンパイルされ、ラベルごと消える。
        if varname[:-3] in all_varnames or f"{varname[:-3]}_ja" in all_varnames:
            lang_guard = "AZARAC_LANG_EN"
    elif varname.endswith("_ja") or f"{varname}_en" in all_varnames:
        lang_guard = "AZARAC_LANG_JA"
    elif varname.startswith(JA_FAMILY_PREFIX):
        # DCR/JMA 家族で _en 対応表が無いものは日本語-only の表（例: information_serial_code）。
        # ガードが無いと EN 専用ビルドでも表が生き残り、日本語ラベルが漏れる（info_code_label が「巨大地震注意」を返す）。
        # CAMF 家族（qzss_dcx_camf_）は仕様自体が英語なのでこの規則に掛からない。
        lang_guard = "AZARAC_LANG_JA"

    def wrap_guard(expr):
        s = expr.strip()
        if s.startswith("(") and s.endswith(")"):
            return s
        return f"({expr})"

    guards = []
    if category_guard:
        guards.append(wrap_guard(category_guard))
    if lang_guard:
        guards.append(wrap_guard(lang_guard))

    if guards:
        full_guard = " && ".join(guards)
        wrapped_body = f"#if {full_guard}\n\n{body}\n\n#else\n\n"
        if use_optional:
            # AVR シムの optional はリテラル型でないので、スタブは constexpr にできない。
            wrapped_body += "#if defined(__AVR__)\n"
            wrapped_body += (
                f"[[nodiscard]] inline std::optional<std::string_view> {varname}_lookup({kt} id)"
                f" noexcept {{\n")
            wrapped_body += "    (void)id;\n    return std::nullopt;\n}\n"
            wrapped_body += "#else\n"
            wrapped_body += (
                f"[[nodiscard]] inline constexpr std::optional<std::string_view> {varname}_lookup({kt} id)"
                f" noexcept {{\n")
            wrapped_body += "    (void)id;\n    return std::nullopt;\n}\n"
            wrapped_body += "#endif\n\n#endif\n"
        else:
            # const char* is a literal type even on AVR.
            wrapped_body += f"[[nodiscard]] inline constexpr const char* {varname}_lookup({kt} id) noexcept {{\n"
            wrapped_body += "    (void)id;\n    return nullptr;\n}\n\n#endif\n"
    else:
        wrapped_body = f"{body}\n"

    return (
        f"#pragma once\n"
        f"// AUTO-GENERATED from azarashi {ver} — do not edit\n"
        f"// Specs: {SPEC_BASELINE}\n"
        f"// {modname} → {varname}: {len(keys)} entries, strategy {strat}\n"
        f"// Unknown id returns nullptr — callers MUST null-check.\n\n"
        f"#if defined(__AVR__)\n"
        f"#include \"../internal/avr_std/cstdint\"\n"
        f"#include \"../internal/avr_std/optional\"\n"
        f"#include \"../internal/avr_std/string_view\"\n"
        f"#else\n"
        f"#include <cstdint>\n"
        f"#include <optional>\n"
        f"#include <string_view>\n"
        f"#endif\n"
        f'#include "../azaraC.h"\n'
        f'#include "../internal/FlashString.h"\n\n'
        f"namespace azaraC {{\nnamespace def {{\n\n"
        f"{wrapped_body}\n"
        f"}} // namespace def\n}} // namespace azaraC\n"
    )

def write_file(path, text):
    """`text` を `path` に書く。
    Windows の一時的な共有エラーは許容する。

    ファイルスキャナ（Defender、インデクサ）が書き出したばかりのヘッダを一瞬掴むことがあり、Windows ではそれが共有違反ではなく OSError(EINVAL) として現れる。
    そのまま生成全体が中断し、ツリーが中途半端に更新された状態で残る。
    CI は Linux なので起きないが、中途半端なツリーは本物のドリフト失敗と区別できないため、諦める前に短くリトライする。
    """
    for attempt in range(5):
        try:
            with open(path, "w", encoding="utf-8", newline="\n") as f:
                f.write(text)
            return
        except OSError:
            if attempt == 4:
                raise
            time.sleep(0.2 * (attempt + 1))

def render_definitions(data, out_dir, write_version=True):
    """検証済み JSON データから src/definition/*.h を描画する。"""
    validate_definition_data(data)
    os.makedirs(out_dir, exist_ok=True)
    ver = data["azarashi_version"]
    tables = list(render_rows(data))

    # build_header が _en 兄弟を見つけられるように、生成される変数名を先に集める。
    all_varnames = {varname for _, varname, _, _ in tables}

    generated = []
    rendered = []
    for modname, varname, entries, use_optional in tables:
        hdr = build_header(
            modname, varname, entries, ver, all_varnames,
            use_optional_override=use_optional,
        )
        if hdr is None:
            print(f"[SKIP] {varname}: no integer keys", file=sys.stderr)
            continue
        rendered.append((varname, hdr))
        generated.append(varname)

    # すべての描画が成功してから書き込む。途中のテーブルで失敗したときに、
    # 一部だけ新しいヘッダと旧い _index.h / 版マーカーが混在するのを防ぐ。
    for varname, hdr in rendered:
        write_file(os.path.join(out_dir, f"{varname}.h"), hdr)

    # _index.h: 手書きヘッダを最後に置き、生成分はアルファベット順のまま保つ。
    # 手書きは manual/ に置き、「src/definition/ 直下はすべて生成物」を成り立たせる。
    extra_headers = [
        "manual/ublox_qzss_svid_prn_map.h",
        "manual/qzss_dcx_camf_a3_provider_identifier.h",
    ]
    extra_includes = ""
    for h in extra_headers:
        if os.path.exists(os.path.join(out_dir, h)):
            extra_includes += f'#include "{h}"\n'
        else:
            print(f"[WARN] Extra header not found: {h}", file=sys.stderr)
    # 消費者がいないテーブルの古い .h を残してはいけない: そのままコンパイルが通り、黙って出荷されてしまう。
    # 走査は直下のみなので、manual/ ヘッダの古いコピーもここで消える。
    keep = set(generated)
    for name in os.listdir(out_dir):
        if name == "_index.h" or not name.endswith(".h"):
            continue
        if name[:-2] not in keep:
            os.remove(os.path.join(out_dir, name))
            print(f"[REMOVED] {name} (no longer generated)", file=sys.stderr)
    idx = (
        "#pragma once\n"
        f"// AUTO-GENERATED from azarashi {ver} — do not edit\n"
        f"// Specs: {SPEC_BASELINE}\n"
        f"// {len(generated)} generated + {len(extra_headers)} hand-written definition headers\n"
        "\n"
        + "\n".join(f'#include "{a}.h"' for a in sorted(generated))
        + "\n"
        + extra_includes
    )
    write_file(os.path.join(out_dir, "_index.h"), idx)
    if write_version:
        write_version_marker(ver)
    print(f"Generated {len(generated)} headers + _index.h  (azarashi {ver})")

def run(out_dir):
    data = extract_definitions()
    render_definitions(data, out_dir)

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--dump-json", metavar="PATH", help="extract azarashi definitions as JSON and stop")
    mode.add_argument("--from-json", metavar="PATH", help="render headers from validated definition JSON")
    parser.add_argument("--out-dir", default="src/definition")
    args = parser.parse_args()
    if args.dump_json:
        dump_definitions_json(args.dump_json)
    elif args.from_json:
        render_definitions(load_definition_data(args.from_json), args.out_dir)
    else:
        run(args.out_dir)
