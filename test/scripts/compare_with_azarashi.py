#!/usr/bin/env python3
"""compare_with_azarashi.py — azarashi vs azaraC 出力比較スクリプト

realdata/ の実際のQZSSメッセージを入力とし、azarashi (リファレンス実装) と azaraC のデコード結果を比較する。

比較は「_raw サフィックスの数値フィールド」を中心に行う。
ラベル文字列は言語・フォーマット差異が多いため、数値の一致を主眼とする。

使い方:
    python test/scripts/compare_with_azarashi.py
    python test/scripts/compare_with_azarashi.py --verbose
    python test/scripts/compare_with_azarashi.py --source history
    python test/scripts/compare_with_azarashi.py --source noto
    python test/scripts/compare_with_azarashi.py --source data_txt
"""

import argparse
import csv
import json
import os
import re
import subprocess
import sys
import urllib.request

try:
    import azarashi
except ImportError:
    print("ERROR: azarashi package not found. Install with: pip install azarashi", file=sys.stderr)
    sys.exit(1)

from _common import (  # type: ignore[import-not-found]
    AZARAC_BIN,
    REALDATA,
    make_qzqsm,
)
from l1s_archive import iter_l1s_records  # type: ignore[import-not-found]


def parse_history(filepath: str) -> list[dict]:
    results = []
    current_dc = None
    with open(filepath, encoding='utf-8') as f:
        for line in f:
            line = line.strip()
            m = re.match(r'^##\s+dc=(\d+)\s+(.+)', line)
            if m:
                current_dc = int(m.group(1))
                continue
            m = re.match(r'^`(\$QZQSM,\d+,[0-9A-Fa-f]+\*[0-9A-Fa-f]{2})`', line)
            if m and current_dc is not None:
                results.append({'nmea': m.group(1), 'source': 'history'})
    return results


def parse_noto_csv(filepath: str) -> list[dict]:
    results = []
    with open(filepath, encoding='utf-8') as f:
        reader = csv.DictReader(f)
        for row in reader:
            hex_payload = row['message'].strip()
            nmea = make_qzqsm(57, hex_payload)
            results.append({'nmea': nmea, 'source': 'noto'})
    return results


def parse_data_txt(filepath: str) -> list[dict]:
    results = []
    with open(filepath, encoding='utf-8') as f:
        for line in f:
            hex_payload = line.strip()
            if hex_payload:
                nmea = make_qzqsm(57, hex_payload)
                results.append({'nmea': nmea, 'source': 'data_txt'})
    return results


def download_l1s_archive(url: str, filepath: str) -> None:
    """途中で切れたファイルを残さないよう、全体を受信し形式を確かめてから保存する。"""
    with urllib.request.urlopen(url, timeout=120) as response:
        data = response.read()  # Content-Length に満たなければ http.client.IncompleteRead
    for _ in iter_l1s_records(data):
        pass
    partial = filepath + ".part"
    try:
        with open(partial, "wb") as f:
            f.write(data)
        os.replace(partial, filepath)
    except BaseException:
        try:
            os.unlink(partial)
        except OSError:
            pass
        raise


def parse_l1s_archive(filepath: str) -> list[dict]:
    """QZSSのL1SアーカイブバイナリファイルをパースしてNMEAセンテンスを抽出"""
    if not os.path.exists(filepath):
        os.makedirs(os.path.dirname(filepath), exist_ok=True)
        file_id = os.path.basename(filepath)
        url = f"https://sys.qzss.go.jp/dod/api/get/l1s?id={file_id}"
        print(f"Downloading L1S archive {file_id} from QZSS API...")
        try:
            download_l1s_archive(url, filepath)
            print(f"Saved to {filepath}")
        except Exception as e:  # noqa: BLE001 — 通信・形式の多様な例外
            print(f"ERROR: Failed to download L1S archive: {e}", file=sys.stderr)
            sys.exit(1)

    with open(filepath, "rb") as f:
        data = f.read()

    results = []
    for record in iter_l1s_records(data):
        # デコード対象は DCR (MT43) および DCX (MT44) のみ
        if record.message_type not in (43, 44):
            continue
        svid = record.prn - 128 if record.prn >= 128 else record.prn
        # 63文字の16進数（252ビット）のペイロードを作成
        hex_payload = record.message.hex()[:-1].upper()
        results.append({'nmea': make_qzqsm(svid, hex_payload), 'source': 'l1s'})
    return results


# azarashi でデコード



def decode_with_azarashi(nmea: str) -> dict:
    try:
        r = azarashi.decode(nmea.strip())
        return r.get_params()
    except Exception as e:  # noqa: BLE001 — azarashi が多様な例外
        return {"_error": str(e)}


def decode_with_azarashi_json(nmea: str) -> dict | None:
    """azarashi の JSON v2 レコード（`to_json_dict`）。

    `get_params()` には津波の高さの境界が無く、境界は v2 レコードの `data.forecasts[i].height.range{lower,upper}` にしか出ないためこちらを使う。
    失敗時は None（呼び出し側で SKIP として扱う）。
    """
    try:
        return azarashi.json.to_json_dict(azarashi.decode(nmea.strip()))
    except Exception:  # noqa: BLE001 — azarashi が多様な例外
        return None


def _num_eq(a, b) -> bool:
    """境界値の比較。None 同士は一致、片方だけ None は不一致。

    `values_equal` は None を 0/"" に正規化してしまうため使わない。
    """
    if a is None or b is None:
        return a is None and b is None
    try:
        return abs(float(a) - float(b)) <= 1e-9
    except (TypeError, ValueError):
        return False


def bounds_diffs(record: dict | None, azarac_msg: dict) -> list[dict]:
    """津波の高さの境界（m）を azarashi と突き合わせる。

    azarashi: `data.forecasts[i].height.range{lower,upper}`。境界を持たない区分は
              `range` キーを出さない = 境界なし。
    azaraC:   同索引の `data.entries[i].height_lower_m` / `height_upper_m`（境界なしは null）。
    戻り値は既存 `build_comparison()` と同じ `{"field","azarashi","azarac"}` の差分リスト。
    """
    if record is None:
        return []
    forecasts = (record.get('data') or {}).get('forecasts') or []
    entries = (azarac_msg.get('data') or {}).get('entries') or []
    rec_type = record.get('type') or ''
    if rec_type not in ('qzss.dcr.tsunami', 'qzss.dcr.northwest_pacific_tsunami'):
        return []  # 津波以外（MT44・降灰など他カテゴリ）は照合しない
    diffs: list[dict] = []
    if len(forecasts) != len(entries):
        diffs.append({
            'field': 'azarashi.data.forecasts 件数 vs azarac.data.entries 件数',
            'azarashi': len(forecasts),
            'azarac': len(entries),
        })
    for i, e in enumerate(entries):
        if i >= len(forecasts):
            break
        height = forecasts[i].get('height') or {}
        rng = height.get('range') or {}
        exp = [rng.get('lower') if 'range' in height else None,
               rng.get('upper') if 'range' in height else None]
        missing_keys = [k for k in ('height_lower_m', 'height_upper_m') if k not in e]
        got = [e.get('height_lower_m'), e.get('height_upper_m')]
        if missing_keys or not _num_eq(exp[0], got[0]) or not _num_eq(exp[1], got[1]):
            suffix = f' (missing: {",".join(missing_keys)})' if missing_keys else ''
            diffs.append({
                'field': (f'azarashi.data.forecasts[{i}].height.range'
                          f' vs azarac.data.entries[{i}].height_lower_m/height_upper_m{suffix}'),
                'azarashi': exp,
                'azarac': got,
            })
    return diffs


def decode_with_azarac(nmeas: list[str], raw: bool = False) -> list[dict]:
    """azaraC CLI ツールを呼び出してデコード"""
    if not os.path.exists(AZARAC_BIN):
        print(f"ERROR: azaraC binary not found: {AZARAC_BIN}", file=sys.stderr)
        print("Build it first with: cd test && make decode", file=sys.stderr)
        sys.exit(1)

    input_text = "\n".join(nmeas) + "\n"
    cmd = [AZARAC_BIN]
    if raw:
        cmd.append("--raw")
    try:
        result = subprocess.run(
            cmd,
            input=input_text,
            capture_output=True,
            text=True,
            timeout=30,
            encoding='utf-8',
            errors='replace',
            check=False,
        )
        if result.returncode != 0:
            print(f"WARNING: azaraC binary returned code {result.returncode}", file=sys.stderr)
            print(f"stderr: {result.stderr}", file=sys.stderr)
            return [{"_error": f"azarac_exit_{result.returncode}"} for _ in nmeas]

        return json.loads(result.stdout)
    except subprocess.TimeoutExpired:
        return [{"_error": "timeout"} for _ in nmeas]
    except json.JSONDecodeError as e:
        print(f"ERROR: Failed to parse azaraC JSON output: {e}", file=sys.stderr)
        return [{"_error": "json_parse_failed"} for _ in nmeas]



def flatten_dict(d: dict, prefix: str = "") -> dict:
    """ネストされたdictをフラット化 (キーは '.' 区切り)"""
    result = {}
    for k, v in d.items():
        key = f"{prefix}.{k}" if prefix else k
        if isinstance(v, dict):
            result.update(flatten_dict(v, key))
        elif isinstance(v, list):
            for i, item in enumerate(v):
                if isinstance(item, dict):
                    result.update(flatten_dict(item, f"{key}[{i}]"))
                else:
                    result[f"{key}[{i}]"] = item
        else:
            result[key] = v
    return result


def normalize_value(v):
    """値を正規化: None → None, 数値文字列→数値, 真偽→bool"""
    if v is None:
        return None
    if isinstance(v, bool):
        return v
    if isinstance(v, (int, float)):
        return v
    if isinstance(v, str):
        try:
            if '.' in v:
                return float(v)
            return int(v)
        except (ValueError, TypeError):
            pass
        if v.lower() in ('true', 'false'):
            return v.lower() == 'true'
    return v



# azarashi のキー名 → azaraC のキー名 (パス)
KEY_MAPPING = {
    # 共通ヘッダ
    "satellite_id": "svid",
    "satellite_prn": None,  # azaraC の svid は PRN（128–191）そのもの
    "message_type": None,  # "DCR"/"DCX" → 43/44
    "report_classification_no": "report_classification",
    "disaster_category_no": "disaster_category",
    "information_type_no": "information_type",
    "report_time": "report_time",  # フォーマット差異あり

    # EEW
    "depth_of_hypocenter_raw": "data.depth",
    "magnitude_raw": "data.magnitude",
    "seismic_epicenter_raw": "data.epicenter",
    "seismic_intensity_lower_limit_raw": "data.intensity_lower",
    "seismic_intensity_upper_limit_raw": "data.intensity_upper",
    "notifications_on_disaster_prevention_raw": "data.notifications",
    "eew_forecast_regions_raw": "data.regions",
    "occurrence_time_of_earthquake": "data.quake_time",

    # 無視するキー (メタデータ・デバッグ用)
    "_ignore": [
        "sentence", "raw", "timestamp", "message", "nmea", "message_header",
        "preamble", "version", "assumptive",
        "report_classification_en", "disaster_category_en", "information_type_en",
        "depth_of_hypocenter", "magnitude",
        # azaraC は service_kind 由来の dcx_type_label (NULL 等) を使用。命名規約差異のため比較しない
        "dcx_message_type",
    ]
}


# azarashi のラベル文字列キー → azaraC の _label 候補パス。
# 候補はスカラー (str) かリスト規則 (配列パス, フィールド名)。
# 種別により配置が異なる場合は複数候補を持つ(例: local_governments は火山が data.local_govs[]、降灰が data.entries[].local_gov_label)。
# いずれかが一致すれば OK。
# 全候補が不在なら比較をスキップする (azarashi のみが持つ構造的フィールド)。
LABEL_MAPPING = {
    "report_classification": ["report_classification_label"],
    "disaster_category": ["disaster_category_label"],
    "information_type": ["information_type_label"],
    "seismic_intensity_lower_limit": ["data.intensity_lower_label"],
    "seismic_intensity_upper_limit": ["data.intensity_upper_label"],
    "seismic_epicenter": ["data.epicenter_label"],
    "long_period_ground_motion_lower_limit": ["data.long_period_lower_label"],
    "long_period_ground_motion_upper_limit": ["data.long_period_upper_label"],
    "eew_forecast_regions": [("data.regions", "label")],
    "notifications_on_disaster_prevention": [("data.notifications", "label")],
    "tsunami_heights": [("data.entries", "height_label")],
    "tsunami_forecast_regions": [("data.entries", "region_label")],
    "seismic_intensities": [("data.entries", "intensity_label")],
    "prefectures": [("data.entries", "prefecture_label")],
    "marine_warning_codes": [("data.entries", "warning_code_label")],
    "marine_forecast_regions": [("data.entries", "region_label")],
    "local_governments": [("data.local_govs", "label"), ("data.entries", "local_gov_label")],
    "ash_fall_warning_codes": [("data.entries", "warning_code_label")],
    "tsunami_warning_code": ["data.warning_code_label"],
    "volcano_name": ["data.volcano_name_label"],
    "ash_fall_warning_type": ["data.warning_type_label"],
    "weather_warning_state": ["data.warning_state_label"],
}


def build_comparison(azarashi_flat: dict, azarac_flat: dict) -> list[dict]:
    """azarashi と azaraC のフラット化結果を比較し、差分リストを返す"""
    differences = []

    ignore_keys = set(KEY_MAPPING["_ignore"])

    for az_key, az_val in azarashi_flat.items():
        if az_key in ignore_keys:
            continue
        if az_key.endswith("_raw"):
            base_name = az_key[:-4]  # "_raw" を除去
            if base_name in KEY_MAPPING:
                azarac_key = KEY_MAPPING[base_name]
                if azarac_key is None:
                    continue
                azarac_val = azarac_flat.get(azarac_key)
                if not values_equal(az_val, azarac_val, azarac_flat, azarac_key):
                    differences.append({
                        "field": f"azarashi.{az_key} vs azarac.{azarac_key}",
                        "azarashi": az_val,
                        "azarac": azarac_val,
                    })

    # ラベル文字列の突合
    for az_key, ac_rules in LABEL_MAPPING.items():
        # スカラーは裸キー、リストは az_key[i] 形式でフラット化される
        has_item = any(k.startswith(f"{az_key}[") for k in azarashi_flat)
        if az_key not in azarashi_flat and not has_item:
            continue
        az_val = azarashi_flat.get(az_key)

        if has_item:
            # リストラベル: azarashi の az_key[i] を候補配列パスの同インデックスと比較
            i = 0
            while True:
                az_item_key = f"{az_key}[{i}]"
                if az_item_key not in azarashi_flat:
                    break
                az_item = azarashi_flat[az_item_key]
                # いずれかの候補が存在して一致すれば OK
                matched = False
                found_any = False
                for rule in ac_rules:
                    if not isinstance(rule, tuple):
                        continue
                    ac_arr, ac_field = rule
                    ac_item_key = f"{ac_arr}[{i}].{ac_field}"
                    if ac_item_key in azarac_flat:
                        found_any = True
                        if values_equal(az_item, azarac_flat[ac_item_key], azarac_flat, ac_item_key):
                            matched = True
                            break
                if found_any and not matched:
                    # 実際の azarac 値を表示 (見つかった最初の候補)
                    ac_display = None
                    for rule in ac_rules:
                        if not isinstance(rule, tuple):
                            continue
                        ac_arr, ac_field = rule
                        ac_k = f"{ac_arr}[{i}].{ac_field}"
                        if ac_k in azarac_flat:
                            ac_display = azarac_flat[ac_k]
                            break
                    differences.append({
                        "field": f"azarashi.{az_item_key} vs azarac.{ac_rules[0][0]}[{i}].{ac_rules[0][1]}",
                        "azarashi": az_item,
                        "azarac": ac_display,
                    })
                i += 1
            continue

        # スカラーラベル: azarashi = "str", azaraC = 候補パス
        matched = False
        for rule in ac_rules:
            if isinstance(rule, tuple):
                continue
            if rule in azarac_flat and values_equal(az_val, azarac_flat[rule], azarac_flat, rule):
                matched = True
                break
        if not matched and any(isinstance(r, str) and r in azarac_flat for r in ac_rules):
            differences.append({
                "field": f"azarashi.{az_key} vs azarac.{ac_rules[0]}",
                "azarashi": az_val,
                "azarac": azarac_flat.get(ac_rules[0]),
            })

    return differences


def values_equal(az_val, ac_val, ac_flat: dict, ac_key: str) -> bool:
    """値を比較 (型の違いを吸収)"""
    if az_val is None and ac_val is None:
        return True
    if az_val is None or ac_val is None:
        # azarashi の null は azaraC の 0 と同等の場合がある
        if az_val is None and ac_val == 0:
            return True
        # azarashi の null は azaraC の空文字ラベルと同等
        if az_val is None and ac_val == "":
            return True
        # azarashi 0.17.1 は長周期地震動階級の code 0 で属性を None のままにし、JSON 側は「該当情報なし / No data」と名付ける。
        # azaraC は定義表のラベルを出すため、この 2 語を None と同値に扱う。
        # ponytail: 語で同値判定するので、同じ語を別の意味で使う表が増えたらキー単位に絞る。
        return az_val is None and ac_val in ("該当情報なし", "No data")
    if isinstance(az_val, list) and isinstance(ac_val, list):
        if len(az_val) != len(ac_val):
            return False
        for a, b in zip(az_val, ac_val):
            if isinstance(a, (int, float)) and isinstance(b, (int, float)):
                if a != b:
                    return False
            elif str(a) != str(b):
                return False
        return True

    az_norm = normalize_value(az_val)
    ac_norm = normalize_value(ac_val)
    if isinstance(az_norm, (int, float)) and isinstance(ac_norm, (int, float)):
        return az_norm == ac_norm

    return str(az_val) == str(ac_val)



def main():
    parser = argparse.ArgumentParser(description="Compare azarashi vs azaraC output")
    parser.add_argument("--source", choices=["history", "noto", "data_txt", "l1s", "all"],
                        default="all", help="Which realdata source to test")
    parser.add_argument("--verbose", "-v", action="store_true", help="Show all differences")
    parser.add_argument("--max-diff", type=int, default=10, help="Max differences to show per case")
    args = parser.parse_args()

    cases = []
    if args.source in ("history", "all"):
        cases.extend(parse_history(os.path.join(REALDATA, 'qzqsm_history.md')))
    if args.source in ("noto", "all"):
        cases.extend(parse_noto_csv(os.path.join(REALDATA, 'qzqsm_20240101-0107_noto.csv')))
    if args.source in ("data_txt", "all"):
        cases.extend(parse_data_txt(os.path.join(REALDATA, 'data.txt')))
    if args.source in ("l1s", "all"):
        cases.extend(parse_l1s_archive(os.path.join(REALDATA, 'Q002_20240101.l1s')))

    print(f"Testing {len(cases)} messages from realdata/ ...")

    nmeas = [c['nmea'] for c in cases]
    if not nmeas:
        print("ERROR: no messages to compare", file=sys.stderr)
        sys.exit(1)
    # この比較は入力ごとに1件の出力を必要とするためParser処理を迂回する
    azarac_results = decode_with_azarac(nmeas, raw=True)
    if len(azarac_results) != len(cases):
        print(
            f"ERROR: azaraC returned {len(azarac_results)} results for {len(cases)} inputs",
            file=sys.stderr,
        )
        sys.exit(1)

    total = 0
    passed = 0
    failed_cases = []
    bounds_compared = 0
    bounds_mismatch = 0

    for i, (case, azarac_msg) in enumerate(zip(cases, azarac_results)):
        nmea = case['nmea']

        azarashi_params = decode_with_azarashi(nmea)

        if "_error" in azarashi_params:
            print(f"  [{i}] SKIP (azarashi error: {azarashi_params['_error']})")
            continue
        if "_error" in azarac_msg:
            print(f"  [{i}] SKIP (azaraC error: {azarac_msg['_error']})")
            failed_cases.append((i, nmea, "azarac_error", azarac_msg['_error']))
            continue

        total += 1

        azarashi_flat = flatten_dict(azarashi_params)
        azarac_flat = flatten_dict(azarac_msg)

        diffs = build_comparison(azarashi_flat, azarac_flat)

        # 津波の高さの境界。azarashi の get_params には無いので v2 レコードを使う。
        if azarac_msg.get('msg_type') == 43 and azarac_msg.get('disaster_category') in (5, 6):
            record = decode_with_azarashi_json(nmea)
            if record is None:
                print(f"  [{i}] SKIP (azarashi json: to_json_dict failed)")
            else:
                bounds_compared += len((azarac_msg.get('data') or {}).get('entries') or [])
                bd = bounds_diffs(record, azarac_msg)
                bounds_mismatch += len(bd)
                diffs.extend(bd)

        if not diffs:
            passed += 1
        else:
            failed_cases.append((i, nmea, diffs, None))
            if args.verbose:
                print(f"  [{i}] DIFF ({len(diffs)} differences)")
                for d in diffs[:args.max_diff]:
                    print(f"    {d['field']}: azarashi={d['azarashi']} vs azarac={d['azarac']}")

    print(f"\n{'='*60}")
    print(f"Results: {passed}/{total} passed, {len(failed_cases)} with differences")
    print(f"津波の高さ境界（height_lower_m/height_upper_m）: {bounds_compared} entry を照合、"
          f"不一致 {bounds_mismatch} entry")
    print(f"{'='*60}")

    if failed_cases:
        print("\nFailed cases (showing first 5):")
        for (i, nmea, diffs, err) in failed_cases[:5]:
            if err:
                print(f"  [{i}] ERROR: {err}")
            else:
                print(f"  [{i}] {len(diffs)} diffs: {nmea[:60]}...")
                for d in diffs[:3]:
                    print(f"    {d['field']}: azarashi={d['azarashi']} vs azarac={d['azarac']}")

    sys.exit(0 if len(failed_cases) == 0 else 1)


if __name__ == '__main__':
    main()
