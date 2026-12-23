# azaraC v2 から v3 への移行

## v2.1.0 から v3.0.0 への変更

### カスタムフレーマ

`azaraC::internal::IFramer` と `azaraC::internal::Frame` は `azaraC::IFramer`、`azaraC::Frame` になりました。内部ヘッダの代わりに `<IFramer.h>` と `<Frame.h>`（またはまとめて `<azaraC.h>`）を使い、継承元と `feed()` の引数型を更新してください。フレーマは引き続き呼び出し側が所有し、`Parser` より長く生存させます。[カスタムフレーマの例](../examples/custom_framer/custom_framer.ino)を参照してください。

### 南海トラフの集約進捗

`Parser::getNankaiBuffer()` は削除されました。集約の進捗を見るには、受信した電文の値から公開キーを作り、`getNankaiProgress()` を呼びます。

```cpp
#if AZARAC_ENABLE_NANKAI
azaraC::NankaiEventKey key{info_code, report_month, report_day, report_hour,
                          report_minute, information_type, report_classification};
azaraC::NankaiProgress progress;
if (parser.getNankaiProgress(key, progress)) {
    // progress.received_count / progress.total_pages などを参照
}
#endif
```

キーには正規化前の報告時刻と、発表・取消および実警報・訓練を区別するための `information_type`、`report_classification` を指定します。
未完成ページは `feed()` が出力しないため、受信途中のキーは通常の `Parser` 出力からは作れません。
進捗を追う側が送信予定の事象を既知として持つか、独自にフレームを復号してキーを作る用途です。
取得するのは進捗のコピーで、キーが無ければ `false` を返して出力を変更しません。
完成した本文は、`feed()` が返した `Message` の `getMt43()->getNankai()` で参照します。v3 では本文長が 0 で完了した場合も `is_aggregated` が `true`（`aggregated_len == 0`、`aggregated_text_ptr == nullptr`）になるため、本文の有無は `aggregated_len > 0` で判定してください。
本文ポインタの寿命については [API リファレンス](api-reference.md#nankaidata南海トラフ地震)を参照してください。

### 無効にしたカテゴリの公開型・アクセサ

`AZARAC_ENABLE_EEW=0` など、MT=43 のカテゴリを無効にすると、対応するペイロード型とアクセサ（例: `azaraC::EewData`、`Mt43Data::getEew()`）は存在しなくなります。複数の構成で使うコードでは、呼び出しだけでなく型の参照も `#if AZARAC_ENABLE_EEW` などで囲んでください。南海トラフを無効にすると `NankaiEventKey`、`NankaiProgress`、`getNankaiProgress()` も除外されます。

`AZARAC_ENABLE_DCX_CAMF=0` は例外で、`Mt44Data` と `getMt44()` は残り、`getMt44()` は常に `nullptr` を返します。

### MT=44 の楕円方位角

`DecodedEllipseCore::azimuth_decideg` は `azimuth_microdeg` に改名されました。格納値も従来の 10 倍の microdegrees（×1,000,000）になり、45 度は `4500000` ではなく `45000000` です。JSON の `azimuth_deg` 出力は変わりません。

### JSON スキーマ

`toJson()` の出力はMT=43とMT=44の両方で `schema_version: 3` になります。厳密に検証する読み手は、従来の出力を版2、新しい出力を版3として区別してください。版3のままキーが追加されることがあるので、未知のキーは無視してください。主な変更点は次のとおりです。全体の構造は [JSON出力仕様](json-formats.md) を参照してください。

- 津波の `data` に `notifications` 配列を追加しました。通知がない場合も空配列を出力します。
- ルート直下に `is_test` を追加しました。MT=43は `report_classification` が `7` なら `true`、`1..3` なら `false`、未知値や予約値は `null` です。MT=44は `dcx_type` が `"NULL"` なら `null`、`a1` が `0` なら `true`、`1..3` なら `false`、未知値は `null` です。`invalid_mt43` / `invalid_mt44` / `unsupported_msg_type` では省略します。
- `unsupported_category` の `note` を `data` 内からルート直下へ移動しました。出力は `"data":{},"note":"unsupported_category"` です。下流のパーサは `msg_type` より先に `"note" in msg` を確認してエラー枝を分離してください。
- `crc24` は下位24bitのみを6桁の大文字16進数で出力する契約に明確化しました。上位8bitは切り捨てます。
- 津波と北西太平洋津波の `height_lower` / `height_upper` を `height_lower_m` / `height_upper_m` に改名し、`arrival_status` を常時出力に変更しました。到着時刻を正常に解決できたときは `arrival_status: null` が出力されます。
- 震源と台風の `lat_deg` / `lon_deg` を `lat_d` / `lon_d` に改名しました。MT=44の楕円が持つ `lat_deg` / `lon_deg` は変更していません。
- 南海トラフの `truncated` とMT=44の `additional_area.head_to_area` を数値ではなくJSONのbool型に変更しました。南海トラフの集約時は本文長が0でも `text_hex[]` へフォールバックせず `text_utf8: ""` を出力します。
- MT=44の `a1_msg_type` を生値の `a1` と文字列の `a1_msg_type_label` に分離し、重複していた `target_area_code` を削除しました。
- `jalert_target.prefectures[].position` を `code` に改名し、拡張部の `ex_vn` は種別を問わず `data.ex_vn` 直下へ統一しました。
- MT=44の `NullMessage` では `a1` が `0`、`a1_msg_type_label` が `"Test"` のまま出力されます。実警報の判定では `a1 == 0` 単独で試験扱いせず、`!note && dcx_type !== "NULL" && is_test === false` を前提に `a1 in {1, 2}` を発報、`a1 == 3` を解除報として扱ってください。

### 非 AVR の Parser RAM

非 AVR で南海トラフを有効にしたときの `AZARAC_NANKAI_BUFFERS` の既定値は 1 から 2 になり、実警報と訓練・試験を並行して集約できます。既定構成の `Parser` は約 5.4 KB からホスト実測 6,616 B（x86_64 -O2）になります。実際の RAM 使用量は対象ボード、コンパイラ、ビルド設定によって異なるため、更新後に再計測してください。RAM を優先する場合は、全翻訳単位に `-DAZARAC_NANKAI_BUFFERS=1` を指定して同時集約数を 1 に戻せます。AVR プリセットは 1 のままで、南海トラフ自体は既定で無効です。

## v2.0.x 以前からの移行時にあわせて確認する項目

以下の変更は v2.1.0（`main`）時点で既に導入済みです。v2.0.x 以前から直接 v3.0.0 へ移行する場合は、あわせて確認してください。

### Parser のコピーとムーブの禁止

`Parser` のコピーコンストラクタ、ムーブコンストラクタ、および各代入演算子は `= delete` です。dedup テーブルや南海トラフの集約バッファの二重確保と、カスタムフレーマの二重参照を防ぐためです。値渡しやコンテナへの値格納はコンパイルエラーになるため、参照またはポインタで扱ってください。

### EEW の予報区配列

`EewData::regions[80]` と `region_count` は廃止され、電文と同じビット配置の `region_bitmap[10]` に置き換わっています。プログラムから予報区を参照・設定する場合は `regionCount()`、`regionAt(i)`、`addRegion(code)` を使ってください。`toJson()` の `regions` 出力は変わりません。

```cpp
const uint8_t count = eew->regionCount();
for (uint8_t i = 0; i < count; ++i) {
    const uint8_t region_code = eew->regionAt(i);
    // 1..80 の予報区コードを処理する
}
```

### AVR 大容量ボードの DCX/CAMF オプトイン化

`__AVR__` ビルドではチップ名による `AZARAC_AVR_LARGE_FLASH` の自動有効化を廃止し、ATmega2560 などの大容量ボードでも既定では SEISMIC と TSUNAMI のみ有効になります。MT=44 を使う場合は、ビルドフラグに `-DAZARAC_AVR_LARGE_FLASH=1` または `-DAZARAC_ENABLE_DCX_CAMF=1` を明示してください。

### MT=44 の構造体変更

- 拡張部の `ex_lalert_local`、`ex_jalert`、`ex_outside` は、`Mt44Data` 直下から共用体 `ex` のメンバへ移動しました。`ex_kind` を確認したうえで `mt44->ex.ex_lalert_local` のようにアクセスしてください。
- `Mt44Decoded` から `service_kind`、`is_null_message`、`b2_hazard_center_present`、`target_area_code` の4つのミラーフィールドを削除しました。代わりに `mt44->service_kind`、`mt44->is_null_message`、`mt44->camf.b2_present`、`mt44->ex.ex_lalert_local.ex1` を参照してください。
- `DecodedAdditionalArea::ellipse` の型を `DecodedEllipse` から `DecodedEllipseCore` に変更し、B1 精密化用の `b1_*` フィールドを除きました。

### 津波エントリのビットフィールド化

`TsunamiEntry` と `NwPacTsunamiEntry` の `arrival_time_raw`、`height_code`、`region_code` はビットフィールドになっています。値の読み書きは従来どおりですが、これらのメンバへのポインタや参照を取得するコードはコンパイルエラーになります。
