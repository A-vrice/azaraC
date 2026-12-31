# azaraC

<img src="logo.svg" alt="azaraCのlogo" height="128">

![CI](https://img.shields.io/github/actions/workflow/status/A-vrice/azaraC/ci.yml?style=flat-square&label=CI&logo=githubactions)  ![CodeQL](https://img.shields.io/github/actions/workflow/status/A-vrice/azaraC/codeql-run.yml?style=flat-square&label=CodeQL&logo=github)  ![Last Commit](https://img.shields.io/github/last-commit/A-vrice/azaraC?style=flat-square&logo=git)

[![Release](https://img.shields.io/github/v/release/A-vrice/azaraC?style=flat-square&logo=data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHhtbDpzcGFjZT0icHJlc2VydmUiIGlkPSJfeDMyXyIgeD0iMCIgeT0iMCIgc3R5bGU9IndpZHRoOjQ4cHg7aGVpZ2h0OjQ4cHg7b3BhY2l0eToxIiB2aWV3Qm94PSIwIDAgNTEyIDUxMiI+PHN0eWxlPi5zdDB7ZmlsbDojNGI0YjRifTwvc3R5bGU+PHBhdGggZD0iTTM3OC40IDBIMTk1LjFsLTkuMyA5LjNMNTcgMTM4LjFsLTkuMyA5LjN2Mjc4LjdhODYgODYgMCAwIDAgODUuOSA4NS45aDI0NC44YTg2IDg2IDAgMCAwIDg1LjktODUuOVY4NmE4NiA4NiAwIDAgMC04NS45LTg2bTU0IDQyNi4xYTU0IDU0IDAgMCAxLTU0IDU0LjFIMTMzLjZhNTQgNTQgMCAwIDEtNTQtNTRWMTYwLjVoODMuNmE0NSA0NSAwIDAgMCA0NS00NVYzMS43aDE3MC4yYTU0IDU0IDAgMCAxIDU0IDU0LjF6IiBjbGFzcz0ic3QwIiBzdHlsZT0iZmlsbDojZmZmZmZmIi8+PHBhdGggZD0iTTIwNy41IDI3Ni4xYzQuNy02LjkgNS44LTkuNyA1LjgtMTMuOCAwLTUuMi0zLjUtOS41LTEwLjUtOS41aC00My40Yy02IDAtOS41IDMuOC05LjUgOSAwIDUuMSAzLjUgOC44IDkuNSA4LjhoMjkuM3YuMmwtMzQgNTAuMmMtNC42IDYuNi02LjMgOS45LTYuMyAxNC42IDAgNS4yIDMuNiA5LjUgMTAuNCA5LjVoNDVjNi4xIDAgOS41LTMuNiA5LjUtOC44IDAtNS4xLTMuNC05LTkuNS05SDE3M3YtLjJ6bTQwLjItMjQuMWMtNS45IDAtMTAgNC4yLTEwIDEwLjZ2NzIuOGMwIDYuNCA0LjEgMTAuNiAxMCAxMC42IDUuNyAwIDkuOS00LjIgOS45LTEwLjZ2LTcyLjhjMC02LjQtNC4yLTEwLjYtMTAtMTAuNm03NS43LjhoLTI4LjVjLTUuNCAwLTguNyAzLjUtOC43IDguOHY3My44YzAgNi40IDQuMiAxMC42IDEwIDEwLjZzMTAtNC4yIDEwLTEwLjZWMzEzcTAtLjkuOC0uOWgxNi40YzIwLjEgMCAzMi4yLTEyLjIgMzIuMi0yOS42IDAtMTcuNi0xMi0yOS43LTMyLjItMjkuN20tMS4yIDQySDMwN3EtLjggMC0uOC0uN3YtMjMuM3EwLS44LjgtLjhoMTUuMmM4LjQgMCAxMy41IDUgMTMuNSAxMi41cy01IDEyLjQtMTMuNSAxMi40IiBjbGFzcz0ic3QwIiBzdHlsZT0iZmlsbDojZmZmZmZmIi8+PC9zdmc+)](https://github.com/A-vrice/azaraC/releases)  [![License: MIT](https://img.shields.io/badge/License-MIT-blue?style=flat-square&logo=data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSI4MDAiIGhlaWdodD0iODAwIiBhcmlhLWhpZGRlbj0idHJ1ZSIgdmlld0JveD0iMCAwIDE0IDE0Ij48cGF0aCBkPSJNMi4xNzggMTAuMjY2di0uOTkxaC4yNjh2MS43NjdoLjQ4MmMuNDQ2IDAgLjQ4Mi4wMS40ODIuMTA4IDAgLjEtLjAzNi4xMDctLjYxNi4xMDdoLS42MTZ6bTEuNTUzLjI0YzAtLjcxMy4wMDUtLjc0OS4xMDctLjc0OXMuMTA4LjAzNi4xMDguNzUtLjAwNS43NS0uMTA4Ljc1Yy0uMTAyIDAtLjEwNy0uMDM2LS4xMDctLjc1bS43NzguNjIzYy0uMjc0LS4yNzQtLjI5OC0uOTEyLS4wNDUtMS4yMTNhLjY2LjY2IDAgMCAxIC42MzctLjE5Yy4xNjYuMDQzLjM5OC4yNjEuMzk4LjM3NyAwIC4xMzItLjIzNC4xMDItLjI5Ni0uMDM4LS4wNTYtLjEyOC0uMjIzLS4xNzctLjQyNy0uMTI2LS4zNC4wODUtLjMwMiAxLjA0NS4wNDUgMS4xMzNhLjM4LjM4IDAgMCAwIC40MS0uMTkyYy4wNjgtLjEyNi4yNjgtLjE0Mi4yNjgtLjAyIDAgLjA0NS0uMDcuMTU0LS4xNTcuMjQtLjEzMi4xMzItLjE5OS4xNTctLjQzLjE1Ny0uMjE5IDAtLjMwMi0uMDI2LS40MDMtLjEyOG0xLjQxOS0uMDI0Yy0uMjgxLS4yODEtLjI4Mi0uODktLjAwMi0xLjIwMy4xMzctLjE1My4xODQtLjE3MS40NDYtLjE3MS4yMTggMCAuMzI1LjAyOC40MTQuMTA3YS45Mi45MiAwIDAgMSAuMjY2LjU4N3YuMTM2SDUuOTY3bC4wMzQuMTc0Yy4wNjUuMzM4LjQxOS40NjguNjkuMjU0LjE2Ny0uMTMxLjMzMy0uMTQ0LjI4Ni0uMDIyYS42LjYgMCAwIDAtLjAzMi4xMDZjMCAuMDcyLS4zNi4xODQtLjU5LjE4NC0uMjMxIDAtLjMtLjAyNS0uNDI3LS4xNTJ6bS44NTYtLjgxNmMwLS4wOC0uMTEyLS4yODMtLjE4Mi0uMzNhLjUuNSAwIDAgMC0uMjItLjA0Yy0uMTkgMC0uMjU3LjA0LS4zNC4xOTctLjExLjIxLS4wNzguMjMuMzQuMjMuMjQ5IDAgLjQwMi0uMDIxLjQwMi0uMDU2em0uNTkuMjE4YzAtLjcxNC4wMDQtLjc1LjEwNi0uNzVxLjEwOC0uMDAxLjEwNy4xMTJjMCAuMTA4LjAwNi4xMDcuMTY1LS4wMjcuMjE4LS4xODMuNDg5LS4xODYuNjY4LS4wMS4xMjUuMTI1LjEzMS4xNjMuMTMxLjc3NyAwIC42MS0uMDA2LjY0NS0uMTA3LjY0NXMtLjEwNy0uMDM2LS4xMDctLjUzMmMwLS43LS4wNDEtLjgwNy0uMzEyLS44MDctLjMzNCAwLS4zOTcuMTE1LS40MjcuNzc3LS4wMjIuNTA0LS4wMzUuNTYyLS4xMjUuNTYyLS4wOTMgMC0uMS0uMDUzLS4xLS43NXptMS42NzkuNjg3YS40NC40NCAwIDAgMS0uMTczLS4xODRjLS4wNTEtLjExMi0uMDQ1LS4xMjguMDQ3LS4xMjguMDU5IDAgLjE1NS4wNDguMjEzLjEwNy4wNy4wNy4xNzkuMTA3LjMxMi4xMDcuMjYgMCAuNC0uMS4zNzYtLjI3LS4wMTQtLjEwNC0uMDY5LS4xNDYtLjI2LS4yMDItLjQxNS0uMTItLjU4OS0uMjE5LS42NDQtLjM2My0uMTY3LS40NC41NjQtLjcyNC45OTMtLjM4Ny4xNTYuMTIzLjE2OC4xOC4wNDUuMjI3LS4wNTMuMDIxLS4xMjctLjAxLS4xODktLjA3NS0uMTIxLS4xMy0uNDc5LS4xNDktLjU3Ny0uMDMxLS4xMjkuMTU1LS4wNC4yNTguMzMuMzc4LjQ1Ni4xNDguNTI1LjIwNy41MjQuNDQ4IDAgLjIyNC0uMDM1LjI4OC0uMTk2LjM3NC0uMTQ0LjA3NS0uNjQ1LjA3NS0uODAxIDB6bTEuNTQ1LS4wMmMtLjI3LS4xOS0uMzY3LS43MjktLjItMS4xMjYuMTQ5LS4zNTguNzQ2LS40NTQgMS4wMzUtLjE2NS4xMjMuMTI0LjI1LjU4LjE4LjY1LS4wMTUuMDE1LS4yNTIuMDI3LS41MjcuMDI3LS41IDAtLjUgMC0uNS4xMzcgMCAuMzI0LjQ2OC41Mi42OTcuMjkyLjA1OS0uMDYuMTQzLS4xMDcuMTg3LS4xMDcuMTI3IDAgLjA5NC4xNDItLjA2LjI2NC0uMTc1LjEzNy0uNjMzLjE1My0uODEyLjAyN3ptLjc3LS45MTJhLjUuNSAwIDAgMS0uMDMyLS4xM2MwLS4xMS0uMTgzLS4yMTQtLjM3NS0uMjE0LS4yMiAwLS4zNzQuMTM4LS4zNzQuMzMzIDAgLjA4My4wNTIuMDk1LjQwNy4wOTUuMzUgMCAuNDAzLS4wMTIuMzc1LS4wODV6bS03LjYzNy0uOTZjMC0uMDk4LjAyOS0uMTM0LjEwNy0uMTM0LjA3OSAwIC4xMDguMDM2LjEwOC4xMzRzLS4wMy4xMzQtLjEwOC4xMzQtLjEwNy0uMDM2LS4xMDctLjEzNE0xLjY0MyA4LjIzMXYtLjI5NUgxdi0uNTg5aC42NDN2LS41ODlIMVYyLjc0MWg1LjA4OHY0LjAxMmwtLjMwOC4wMTYtLjMwOC4wMTYtLjAxNi4yOC0uMDE3LjI4MmguNjQ5di41ODloLS42NDJ2LjU4OWgtLjY0NHYtLjU4OWguNjQzdi0uNTg5aC0uNjQ4bC4wMTYtLjI4MS4wMTYtLjI4MS4zMDgtLjAxNi4zMDgtLjAxNnYtLjUyNWwtLjMwOC0uMDE2LS4zMDgtLjAxNi0uMDE0LTEuMDg1TDQuOCA0LjAyN2gtLjc0N3Y0LjQ5OWgtLjk2NHYtNC41aC0uODA0djIuMTk3aC0uNjQydi41MzVoLjY0MnYuNTg5aC0uNjQydi41OWguNjQydi41ODloLS42NDJ6bTUuMTk1LTIuNTk4VjIuNzQxaDEuMjg1djUuNzg0SDYuODM4em00LjA3IDIuNTk4di0uMjk1aC0uNTg5di0uNTg5aC41ODl2LS41ODloLS42MTZsLjAxNS0xLjM2Ni4wMTUtMS4zNjVIOC44NzNWMi43NEgxM2wtLjAxNS42M0wxMi45NyA0bC0uNzEuMDE1LS43MS4wMTV2Mi4xOTNoLS42NDhsLjAxNi4yNTQuMDE3LjI1NC4zMDguMDE2LjMwOC4wMTZ2LjU3OWwtLjMwOC4wMTYtLjMwOC4wMTZ2LjUzNWwuMzA4LjAxNi4zMDguMDE2di41ODRoLS42NDN6IiBzdHlsZT0iZmlsbDojZmYwMDAwIi8+PC9zdmc+)](https://github.com/A-vrice/azaraC/blob/main/LICENSE)  ![C++17](https://img.shields.io/badge/C%2B%2B-17-blue?style=flat-square&logo=cplusplus&logoColor=blue)

[![Codacy Grade](https://app.codacy.com/project/badge/Grade/b3588525b57047f89f8d2ee988d155d3)](https://app.codacy.com/gh/A-vrice/azaraC/dashboard) [![Codacy Coverage](https://app.codacy.com/project/badge/Coverage/b3588525b57047f89f8d2ee988d155d3)](https://app.codacy.com/gh/A-vrice/azaraC/dashboard) [![OSSF Scorecard](https://img.shields.io/ossf-scorecard/github.com/A-vrice/azaraC?style=flat-square&label=Scorecard)](https://scorecard.dev/viewer/?uri=github.com/A-vrice/azaraC) [![SLSA Level3](https://img.shields.io/badge/SLSA-Level3-brightgreen?style=flat-square&logo=data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHZpZXdCb3g9IjAgMCA3MDAgNzAwIj48cGF0aCBmaWxsPSIjZmY2NzQwIiBkPSJNMTI1IDFRODIgNiA1MCAzM0MzOSA0MyAyNCA1OSAyNSA2MWw4IDEyIDcgMTIgMzQgNDYgMjAgMjRhMTAzNCAxMDM0IDAgMCAwIDcyIDc1cTExIDExIDEyIDhhODM4IDgzOCAwIDAgMCAyMTMtODRsNTMtMzNhODI0IDgyNCAwIDAgMCA5Ni03Nmw0My00My0zLTF6bTQ5NiAzNGE4OTQgODk0IDAgMCAxLTk4IDkwbC0xNSAxMi0xOCAxMy03NyA0OGMtOCA2LTUzIDI5LTcwIDM2YTg5NyA4OTcgMCAwIDEtMTExIDQybC03IDIgOSA4IDEyIDkgNDkgMzJhODY4IDg2OCAwIDAgMCA4NSA0NWw0NiAxOSA1IDIgMTMgNSAzMyAxMSA3IDIgOC02YzktNiAzMS0yNSAzOS0zMmwxMy0xMmE5MTAgOTEwIDAgMCAwIDY2LTY5bDExLTE0YzMtMiAyOS0zOCAzMi00Mmw0MC02MSA3LTExdi0xOWwtMi0yNi0yLTEwYy0xLTctNy0yNS0xMS0zMmExNDYgMTQ2IDAgMCAwLTQ4LTU0bC0zLTJ6TTEgMTE5djQ2MmgxOGwyMi0xIDEyLTIgMTEtMSA5LTEgMTgtMiAxNC0yIDktMSA4LTEgNy0yIDIxLTMgNy0yIDctMiA3Ny0yMSA3MC0yNyAxMy02YTk3MiA5NzIgMCAwIDAgODEtNDJsMjgtMTctNi0zYTg4OSA4ODkgMCAwIDEtMjY0LTE1MWwtNy01LTctNy03LTYtMTItMTEtNjUtNjYtNTMtNjgtMTAtMTN6Ii8+PHBhdGggZmlsbD0iI2ZmNjc0MCIgZD0iTTY5OCAyNTlhOTM3IDkzNyAwIDAgMS02MSA3NyA5ODQgOTg0IDAgMCAxLTczIDc1IDg2NyA4NjcgMCAwIDEtMjQ1IDE1M2wtMTcgNy0xMyA1LTIwIDctNjAgMTlhOTM2IDkzNiAwIDAgMS0xMTUgMjNsLTkgMS0xOSAyLTEwIDEtMTQgMS0yMiAxYy0xIDIgMTIgMTggMjAgMjdsMTUgMTMgMjIgMTRxMTUgOCAzNSAxMmwxMCAzaDQ1NmwxMC0zYTE0MSAxNDEgMCAwIDAgMTEwLTExM2MyLTExIDItMTYgMi0xNjlWMjU3eiIvPjwvc3ZnPg==)](https://github.com/A-vrice/azaraC/releases)

準天頂衛星みちびき（QZSS）が送信するL1S信号の災危通報メッセージをデコードする、Arduino向けのC++17ライブラリです。
[azarashi](https://github.com/nbtk/azarashi)(Python)の移植です。
外部依存はなく、ヒープの動的割り当てもしません。

## 対応メッセージ

| msg_type | 規格            | 名称            |
|----------|-----------------|-----------------|
| 43       | [IS-QZSS-DCR-017](https://qzss.go.jp/technical/download/is_qzss_dcr_017_agree.html) | DCR 12種類（QZQSM） |
| 44       | [IS-QZSS-DCX-004](https://qzss.go.jp/technical/download/is_qzss_dcx_004_agree.html) | DCX / CAMF（L-Alert, J-Alertなど） |

定義テーブル生成に使用したazarashiのバージョンは[`.azarashi-version`](.azarashi-version)に記載しています。

MT=44のBフィールド（B1–B4）とC10は [EWSS CAMF Issue 1.2](https://www.gsc-europa.eu/electronic-library/programme-reference-documents/galileo-in-force/ewss) に基づきます。

AVR（Uno・Megaを含む）は既定でSEISMIC/TSUNAMIのみ有効です。
無効にしたカテゴリは定義テーブルがコンパイルされず、12種類のpayload型すべてがカテゴリ単位で除外されます。`Mt43Data` のRAMも、残ったカテゴリの最大型まで縮みます。`AZARAC_ENABLE_DEDUP=0` で重複排除テーブル（既定4 KB / AVR 512 B）も外せます。

- `Message` のサイズはAVR（ATmega328P、avr-gcc `-Os`）で91 Bです。
  AVRプリセットの値で、DCRの全カテゴリを有効にしてもpayloadの最大は津波の69 Bのままなので、91 Bは変わりません。
  DCX/CAMFを追加すると `Mt44Data` が最大になり199 Bです。
  ホスト（g++、全カテゴリ + DCX/CAMF）では240 Bです。
- 津波の通知ラベル（`notifications[].label`）はAVRプリセット（EEW/震源も無効）では既定で出ません（コードは出ます）。津波単独で有効化するには `-DAZARAC_TSUNAMI_NOTIFICATION_LABELS=1`（Flash約5.8 KB、共有バッファは通常640 B、DCX/CAMF有効時は800 B）。EEWか震源を有効にすると表が共有されラベルも出ます
- EEWと震源はAVRプリセットで無効なので `getEew()` / `getHypocenter()` は既定で使えません。
  有効化する場合は `-DAZARAC_ENABLE_EEW=1` / `-DAZARAC_ENABLE_HYPOCENTER=1`
- MT=44は `-DAZARAC_AVR_LARGE_FLASH=1` または `-DAZARAC_ENABLE_DCX_CAMF=1` で有効化します（Flashが64KBを超えるボードが対象）
- Flash/SRAMの実測値はavr-gccの版によって変わります。`make -C test bench` がゲートするのは「SRAMが増えないこと」と「コア/自前の表が64 KiB窓に残ること」で、絶対バイト数ではありません（手元のavr-gcc 15.2実測: UnoプリセットFlash 18,552 B / 静的RAM 108 B、Mega + DCX/CAMF 146,906 B / 静的RAM 858 B）。なお、これらのFlash/RAM値はどちらも `test/bench/avr/probe.cpp` の値で、RAMは静的RAM（`.data` + `.bss`）のみです。`main()` のスタック上に置かれる `Parser`（AVRプリセットで約0.7 KB）や `Message`（Unoプリセットで91 B、DCX/CAMF有効時は199 B）、およびArduinoコアは含みません。実スケッチ（`examples/basic_uno`、arduino:avr 1.8.7同梱avr-gcc 7.3.0実測）ではUnoプリセットでFlash 22,866 B / グローバルRAM 1,055 B、Mega + DCX/CAMFでFlash 151,096 B / グローバルRAM 1,899 Bとなり、スタック使用量（`feed()` でAVR約429 Bなど）が別途必要です
- ラベルの言語は `-DAZARAC_LANG_JA=0 -DAZARAC_LANG_EN=1` で英語に切り替えられます（既定は日本語。両方1で `_label_en` 併記）
- 南海トラフの集約テキスト（`NankaiData::aggregated_text_ptr`）は `Parser` 内部への借用ポインタです。
  `Message` をコピーしても所有権は移らず、次の `feed()` / `reset()`、または `updateClock()` が時計の世代変更・大きな後退を検出したときに内容が変わります。
  `feed()` が `true` を返した直後にコピーするか、`toJson()` で出力してください（[APIリファレンス](docs/api-reference.md#nankaidata南海トラフ地震)、[ExamplesのRTOS実装](examples/rtos_freertos/rtos_freertos.ino)）

## インストール

パッケージマネージャーから導入できます:

```bash
# Arduino Library Manager（Arduino IDE / arduino-cli）
arduino-cli lib install azaraC

# PlatformIO
pio pkg install --library "a-vrice/azaraC"
```

開発版はgit cloneでも導入できます:

```bash
# Arduino IDE
git clone https://github.com/A-vrice/azaraC <PROJECT_DIR>/libraries/azaraC

# PlatformIO
git clone https://github.com/A-vrice/azaraC <PROJECT_DIR>/.pio/libdeps/<TARGET_BOARD>/azaraC
```

> **注:** 本ライブラリはC++17必須です。
> Arduino IDE / PlatformIOのビルドで `-std=gnu++17` を指定してください（設定例は [`platformio.ini.example`](platformio.ini.example) を参照）。

## ドキュメント

- [はじめに（クイックスタート・Examples・コンパイル時設定）](docs/getting-started.md)
- [APIリファレンス](docs/api-reference.md)
- [v2 から v3 への移行ガイド](docs/migration-v3.md)
- [アーキテクチャ](docs/architecture.md)
- [JSON出力フォーマット（azarashiとの差分）](docs/json-formats.md)
- [Examples一覧](examples/README.md)
- [WebAssembly版（ブラウザ・Node.js）](https://github.com/A-vrice/azaraC/tree/main/wasm)
- [開発者ガイド（ビルド・テストなど）](docs/developer-guide.md)

## コミュニティ

バグ報告、機能要望、ドキュメント改善を歓迎します。
参加するときは[行動規範](https://github.com/A-vrice/azaraC/blob/main/CODE_OF_CONDUCT.md)を守り、貢献の進め方は[コントリビューションガイド](https://github.com/A-vrice/azaraC/blob/main/CONTRIBUTING.md)を参照してください。
Issue と Pull Request にはテンプレートを用意しています。
セキュリティ上の問題は公開せず、[セキュリティポリシー](https://github.com/A-vrice/azaraC/security/policy)の手順で報告してください。

## ライセンス

[MIT](LICENSE)

本ライブラリは非公式なものであり，準天頂衛星システムサービス株式会社，JAXA，その他公共機関など「みちびき」に関連する組織，ならびにNBTK氏の提供するazarashiとは一切関係ありません。
また本ライブラリは現状有姿で提供され，あるふぁ米およびそのコントリビューターは，受信したメッセージや本ライブラリの出力内容の正確性，完全性，その他のいかなるものについても保証しません。
本ライブラリを使用したことによるいかなる損害についても責任は負いかねます。
また，本ライブラリを利用される際はQZSSの免責条項[参考](https://qzss.go.jp/technical/dod/dc-report/users-manual_agree.html)を確認することを推奨します。

## 問い合わせ

不具合や疑問点は[Issue](https://github.com/A-vrice/azaraC/issues/new/choose)または[作者メールアドレス](mailto:azaraC@vrice.f5.si)までお願いします。
セキュリティ上の問題は公開の Issue ではなく、[セキュリティポリシー](https://github.com/A-vrice/azaraC/security/policy)に記載の連絡先へお願いします。
