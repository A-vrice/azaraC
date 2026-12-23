# Sourcery レビュー設定

azaraC は準天頂衛星みちびき (QZSS) L1S の災害通報メッセージをデコードする Arduino 向け C++17 ライブラリである。
azarashi の Python 実装を移植したもので、MT=43 (DCR/QZQSM) と MT=44 (DCX/CAMF) を扱う。

## レビュー方針

- 指摘は日本語で行う。
- 組込み制約としてヒープ確保を禁止する。
- `new` / `delete` / `malloc` と、確保を伴う標準ライブラリ (`std::string`, `std::vector`, `std::function`, `std::map` など) の導入を指摘する。
- 出力は `Print&` 経由で行う。
- 例外を送出しない。
- 動的確保がないことは `make -C test test-no-alloc`（`--wrap` によるカウンタ）で検証している。
- C++17 未満の記法や Arduino 互換を壊す機能の追加を指摘する。
- 外部依存はゼロを保つ。
- デコード結果の JSON は互換性が重要。
- フィールドの改名・削除、型や意味の変更は `schema_version` を上げる破壊的変更として扱い、根拠を示す。
- フィールドの追加では `schema_version` を上げない。`docs/json-formats.md` と CHANGELOG への記載漏れを指摘する。
- 「表に該当なし」と「定義済みの空ラベル」、未解決時刻の `null` など、センチネル値の区別を潰す変更を指摘する。
- テストは `make -C test run`（doctest 2.x）で実行する。
- テストを通すために期待値を緩める変更や不要に書き換える変更を指摘する。
- テストは誤った実装を落とすためのものである。
- 仕様書 (`qzss-specs/`) はリポジトリに含めていないので、その引用を求めない。
- 判断材料は `src/definition/` の定義テーブル、`docs/`、既存実装とする。

## レビュー対象外

- `src/definition/*.h` の生成済み定義テーブルにはコメントしない。
- `src/definition/manual/` 配下の `ublox_qzss_svid_prn_map.h` と `qzss_dcx_camf_a3_provider_identifier.h` は手書きなので通常のレビュー対象とする。
- `test/doctest.h` にはコメントしない。
- `test/data/*.json` にはコメントしない。
- `test/data/nankai_pages_generated.h` と `test/data/test_realdata_generated.cpp` にはコメントしない。
- `test/data/test_realdata_anchors.cpp` は手書きなので通常のレビュー対象とする。

## 自動生成ファイル

- `src/definition/*.h` は `scripts/gen/gen_definitions.py` が azarashi から生成する自動生成物である。
- 生成済みファイルに現れた問題の原因は生成器側の問題として扱う。
- `src/definition/manual/` 配下は `SKIP_MODULES` で生成対象外なので自動生成物として扱わない。
