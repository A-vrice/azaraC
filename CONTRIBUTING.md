# azaraC へのコントリビューション

azaraC への貢献を歓迎します。
参加するときは [行動規範](CODE_OF_CONDUCT.md) を守ってください。
脆弱性やセキュリティ上の問題は公開の Issue / PR では報告せず、[セキュリティポリシー](.github/SECURITY.md) に従って非公開で連絡してください。

## 貢献の方法

### バグを見つけたとき

[バグ報告テンプレート](https://github.com/A-vrice/azaraC/issues/new?template=bug_report.yml) から Issue を作成してください。
次の情報があると調査を早く始められます。

- 期待した結果と実際の結果
- azaraC のバージョンまたはコミット
- ボード、Arduino core / PlatformIO、コンパイラのバージョン
- 最小限の再現スケッチとビルド設定
- 受信データ（NMEA 文、UBX フレーム、または `.l1s` などの入力）
- デコード結果、シリアル出力、コンパイルエラーのログ

災危通報のデコード結果を扱うため、仕様書の該当箇所や azarashi との出力差分が分かる場合は併記してください。

### 機能を提案したいとき

[機能要望テンプレート](https://github.com/A-vrice/azaraC/issues/new?template=feature_request.yml) から Issue を作成してください。
解決したい課題、想定する利用者、対象ボード、Flash / SRAM 上の制約を書いてください。
QZSS / EWSS CAMF の仕様に関わる提案では、仕様書名と節番号を添えてください。

### ドキュメントを改善したいとき

誤記、古い手順、分かりにくい説明は [ドキュメント改善テンプレート](https://github.com/A-vrice/azaraC/issues/new?template=documentation.yml) から報告してください。
小さな修正は Issue なしで PR を送っても構いません。

### 使い方を質問したいとき

[質問テンプレート](https://github.com/A-vrice/azaraC/issues/new?template=question.yml) から Issue を作成してください。
先に [はじめに](docs/getting-started.md) と [API リファレンス](docs/api-reference.md) を確認すると解決することがあります。

## 開発を始める

詳細な環境構築、プロジェクト構造、テスト、コーディング規約は [開発者ガイド](docs/developer-guide.md) にあります。
最小限の手順は次のとおりです。

```bash
git clone https://github.com/A-vrice/azaraC.git
cd azaraC
make -C test run
```

定義ファイルやテストベクタを再生成するときは、`.azarashi-version` に固定した azarashi を使ってください。

```bash
python -m pip install "azarashi==$(cat .azarashi-version)"
```

ブランチは通常 `main` から切り、現在の v2 系への修正は `main` 向けに出してください。
v3 に向けた破壊的変更や `dev` で進行中の作業に追随する変更は `dev` 向けの方が適切な場合があります。
迷ったときは、先に Issue で相談してください。

## 変更するときのルール

azaraC はメモリの少ないマイコンで災害情報を扱うライブラリです。
次の制約はレビューで特に確認します。

- `new` / `malloc` などの動的メモリ確保を追加しない
- 固定長バッファと所有権の分かる寿命管理を使う
- AVR では標準ライブラリの代わりに `src/internal/avr_std/` のシムを使う
- PROGMEM、SRAM、Flash への影響を確認し、必要な配置マクロを使う
- `src/definition/*.h` は自動生成なので手編集しない（`src/definition/manual/` を除く）
- `test/data/` の生成フィクスチャはスクリプトで再生成する
- 公開 API、JSON、コンパイル時マクロを変えるときはドキュメントとテストも更新する
- Markdown とコメントは固定桁で折り返さず、1 文 1 行で書く

詳しい判断基準は [開発者ガイドのコーディング規約](docs/developer-guide.md#コーディング規約) を参照してください。

## テスト

コードを変更したときは、少なくとも次を実行してください。

```bash
make -C test run
make -C test check-xml
make -C test check-strict-compile
```

変更内容に応じて、次も実行してください。

```bash
# 入力処理や状態遷移を変えた場合
make -C test fuzz FUZZ_ITERATIONS=100000

# PROGMEM、定義テーブル、AVR 向けの変更
make -C test bench

# Arduino / PlatformIO のビルドへ影響する変更
pio run -d test/platformio
```

`check-xml` には cppcheck、`pio run` には PlatformIO、`bench` には AVR ツールチェーンが必要です。
実行できない検査がある場合は、PR で未実施であることを明記してください。
ドキュメントだけの変更ではコードのテストは不要です。

## Pull Request

- 1 つの PR では 1 つの目的に絞る
- PR テンプレートに沿って、変更理由と動作確認を書く
- 関連する Issue があるときは `Closes #123` のようにリンクする
- ユーザー向けの挙動変更では `CHANGELOG.md` の `[Unreleased]` を更新する
- 無関係な整形や生成物の差分を混ぜない
- CI の失敗を確認し、原因が分かる場合は修正する

レビューでは、正確性、メモリフットプリント、AVR / ESP32 など対象環境での差異を確認します。
仕様の解釈が必要な場合は、根拠となる仕様書の節をコメントや PR に残してください。

## ライセンス

PR を送ることで、その貢献を [MIT License](LICENSE) の下で提供することに同意したものとします。
