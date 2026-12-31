# azaraC APIリファレンス

対象バージョン: v3

v2 からの変更点は [v3 移行ガイド](migration-v3.md) を参照してください。

すべてのAPIは `azaraC` 名前空間にあります。取り込みは `#include <azaraC.h>` です。

並びは使う順番に合わせてあります。`Parser` で受けて `Message` から取り出すのが基本で、南海トラフのページ集約とカスタムフレーマは後ろに置きました。内部の設計は [アーキテクチャ](architecture.md)、JSONの形式は [JSON出力仕様](json-formats.md) にあります。

- Parser
- Message
- Mt43Data（MT=43）
- Mt44Data（MT=44）
- TimeFields / LatLon
- toJson
- コンパイル時設定
- 南海トラフのページ集約
- カスタムフレーマ

## Parser

GNSSモジュールからのバイト列を1バイトずつ受けて、デコード済みのメッセージを出すクラスです。

```cpp
// 既定のコンストラクタ（UBX / NMEA を自動判別）
Parser();

// カスタムフレーマを使う場合
explicit Parser(IFramer& framer);
```

コピーとムーブはできません。dedupテーブルや南海トラフのバッファが二重確保になることと、フレーマが呼び出し側の所有であることが理由です。

メモリの目安: ホストの既定構成では 6,616 B（x86_64 -O2 実測）で、静的確保を想定しています。主な内訳は dedup 4 KB と南海トラフ集約バッファ 2 個です。AVRプリセットでは約0.7 KBです。`feed()` のスタック使用量は`-fstack-usage`のフレーム合計でhost -Osが約1,032 B、AVRプリセットが約429 Bです（JSON出力は別の経路です）。

### feed()

```cpp
bool feed(uint8_t byte, Message& out, uint32_t report_unix = 0);
```

| 引数 | 型 | 説明 |
|---|---|---|
| `byte` | `uint8_t` | GNSSモジュールからの1バイト |
| `out` | `Message&` | 出力先。読めるのは戻り値が `true` のときだけ |
| `report_unix` | `uint32_t` | 時刻解決に使う報告のUNIX epoch。0は未解決（DHMフィールドは残りますが `unix_time` は0のまま） |

`feed()` は、新しい電文が1つそろったときだけ `true` を返します。それ以外（受信の途中、CRCの誤り、未対応バージョン、コンパイル時に無効なカテゴリ、仕様上未定義のカテゴリ、43/44以外のMT、重複受信、南海トラフの集約途中）はすべて `false` です。

`false` のとき `out` の中身は不定です。読まないでください。前の電文の値や、復号の途中の値が残っていることがあります。例外は診断用の `unsupported_reason` だけで、復号器が完成したフレームを断ったときに理由が入ります。それ以外の `false` では値は保証されません。

```cpp
azaraC::Parser parser;
azaraC::Message msg;

void loop() {
    while (Serial1.available()) {
        uint8_t byte = Serial1.read();
        uint32_t now = (uint32_t)time(nullptr); // SNTP から取得

        if (parser.feed(byte, msg, now)) {
            // メッセージ受信完了
            processMessage(msg);
        }
    }
}
```

### feed()（一括）

```cpp
bool feed(const uint8_t* data, size_t len, Message& out, uint32_t report_unix = 0);
```

| 引数 | 型 | 説明 |
|---|---|---|
| `data` | `const uint8_t*` | 入力バッファ。`nullptr` は `false` |
| `len` | `size_t` | バイト数。0は `false` |
| `out` | `Message&` | 出力先。読めるのは戻り値が `true` のときだけ |
| `report_unix` | `uint32_t` | 時刻解決に使う報告のUNIX epoch。0は未解決 |

受信バッファをそのまま渡す形です。内部では1バイト版の `feed()` を順に呼ぶので、南海トラフの集約や重複除去を含め、受理・棄却の判定は同じです。
1通以上成立したら原則として `true` を返し、`out` には最後に成立した1通が残ります。成立した後に重複や43/44以外のMTのフレームが続いても、`out` は消えません。
成立しなければ `false` を返し、`out.valid` は `false` です。`nullptr` または長さ 0 では診断用の `out.unsupported_reason` は変更しません。
複数の電文が入っているバッファでは最後の1通以外を取りこぼすので、取りこぼしたくないときは `feedUntilMessage()` を使ってください。
南海トラフ集約の出力が最後の返却候補のまま、同じ呼び出しの後続ページで借用先のバッファが再利用された場合は、同事象が別スロットで再完成していても本文を張り替えず、誤った本文を返さないようにその通知を抑止して `false` を返します。
抑止した通知は重複履歴に残さないので、全ページの再送で再度通知できます。
時計の世代変更や大きな後退でも集約状態ごと破棄され得ます。

```cpp
uint8_t buf[512];
const int bytesRead = client.read(buf, sizeof(buf));
if (bytesRead > 0 && parser.feed(buf, static_cast<size_t>(bytesRead), msg, now)) {
    azaraC::toJson(msg, Serial);
}
```

### feedUntilMessage()

```cpp
size_t feedUntilMessage(const uint8_t* data, size_t len, Message& out, uint32_t report_unix = 0);
```

| 引数 | 型 | 説明 |
|---|---|---|
| `data` | `const uint8_t*` | 入力バッファ。`nullptr` は0を返す |
| `len` | `size_t` | バイト数 |
| `out` | `Message&` | 出力先。読めるのは戻ったときに `out.valid` が `true` のときだけ |
| `report_unix` | `uint32_t` | 時刻解決に使う報告のUNIX epoch。0は未解決 |

先頭から1バイト版の `feed()` を順に呼び、電文が1通成立した時点で止めます。戻り値は消費したバイト数です。
`out.valid` が `true` なら、消費した最後のバイトで電文が成立しています。成立しなかったときは `len` を返し、`out.valid` は `false` です。
残りのバイトを渡し直せば、1つのバッファに入った複数の電文を順にすべて受け取れます。

```cpp
uint8_t buf[512];
const int bytesRead = client.read(buf, sizeof(buf));
size_t n = bytesRead > 0 ? static_cast<size_t>(bytesRead) : 0;
const uint8_t* p = buf;
while (n > 0) {
    size_t used = parser.feedUntilMessage(p, n, msg, now);
    if (msg.valid) azaraC::toJson(msg, Serial);
    p += used;
    n -= used;
}
```

### reset()

```cpp
void reset();
```

フレーマ、デコーダ、重複除去フィルタ、南海トラフの集約バッファを初期状態に戻します。

### updateClock()

```cpp
void updateClock();
```

受信が無い間も64 bit時計を観測し、epoch guard（世代境界と大きな時計後退）を適用します。
`loop()` から定期的に呼ぶことで、2³² ms（約49.7日）以上の無受信期間を跨いでも折り返しを検出でき、古いdedupや南海トラフの履歴による偽の重複抑止を防ぎます。`AZARAC_ENABLE_DEDUP` と `AZARAC_ENABLE_NANKAI` が両方無効な構成では何もしません。
ESP32の `getMillis()` は64 bitの `esp_timer` を使うため、この呼び出しは必須ではありません。AVRなど32 bit `millis()` のみの環境では、周期的な観測が無いまま2³² ms以上空くと折り返し回数を復元できません。
他の Parser 操作と同じタスクから呼んでください。時計の観測で南海トラフ集約が破棄されると、以前返された集約本文への借用ポインタも無効になります。

```cpp
void loop() {
    parser.updateClock();
    while (Serial1.available()) {
        if (parser.feed(Serial1.read(), msg)) { ... }
    }
}
```

## Message

デコード済みのメッセージを格納する構造体です。

| フィールド | 型 | 説明 |
|---|---|---|
| `svid` | `uint8_t` | 衛星ID。QZSS L1S PRN（Satellite ID \| 0x80）。DCRは183–191、DCXの実データには181/182もある |
| `msg_type` | `uint8_t` | メッセージタイプ（43 = DCR、44 = DCX） |
| `crc24` | `uint32_t` | CRC-24Qチェックサム |
| `valid` | `bool` | 妥当性フラグ。`feed()` が `true` を返したときは常に `true` |
| `unsupported_reason` | `UnsupportedReason` | 復号器が完成フレームを断った理由（`None` / `DisabledAtCompileTime` / `UnknownCategory` / `UnsupportedVersion`）。`UnknownCategory` は仕様上未定義のカテゴリと43/44以外のMT |
| `payload_type` | `MsgPayloadType` | ペイロードの種別（`Empty` / `Mt43` / `Mt44`） |

ペイロードはアクセサで取り出します。種別が合わなければ `nullptr` です。書き換える場合のために非const版もあります。

```cpp
Mt43Data*       getMt43();
const Mt43Data* getMt43() const;
Mt44Data*       getMt44();
const Mt44Data* getMt44() const;
```

`AZARAC_ENABLE_DCX_CAMF=0` のとき `getMt44()` は常に `nullptr` を返します。

```cpp
void processMessage(const azaraC::Message& msg) {
    if (msg.msg_type == 43) {
        const azaraC::Mt43Data* mt43 = msg.getMt43();
        if (mt43) {
            uint8_t category = mt43->disaster_category;
            // MT=43 固有の処理
        }
    } else if (msg.msg_type == 44) {
        const azaraC::Mt44Data* mt44 = msg.getMt44();
        if (mt44) {
            auto kind = mt44->service_kind;
            // MT=44 固有の処理
        }
    }
}
```

`clear()` はスカラーを初期値へ戻し、ペイロードを破棄します。

## Mt43Data（MT=43 QZQSM）

JMA DC Reportメッセージのデータ構造です。

| フィールド | 型 | ビット位置 | 説明 |
|---|---|---|---|
| `report_classification` | `uint8_t` | [14..16] | 報告分類（3 bits） |
| `disaster_category` | `uint8_t` | [17..20] | 災害カテゴリ（4 bits） |
| `information_type` | `uint8_t` | [41..42] | 情報種別（2 bits） |
| `event_time` | `TimeFields` | [21..40] | イベント日時（month [21..24] / day [25..29] / hour [30..34] / min [35..40]） |
| `version` | `uint8_t` | [214..219] | Vn。仕様上の値は1で、それ以外は `UnsupportedVersion` として拒否する |

カテゴリごとのペイロードはタグ付きunionに入っていて、対応するgetterで取得します。`active_type` が一致しなければ `nullptr` です。

`AZARAC_ENABLE_<カテゴリ>` を0にすると、そのカテゴリのpayload型（`EewData` など）とgetter自体が存在しなくなります。参照するコードは `#if (AZARAC_ENABLE_<カテゴリ>)` で囲んでください。

| カテゴリID | 名称 | アクセサ |
|---|---|---|
| 1 | 緊急地震速報 (EEW) | `getEew()` |
| 2 | 震源情報 | `getHypocenter()` |
| 3 | 震度情報 | `getSeismic()` |
| 4 | 南海トラフ地震 | `getNankai()` |
| 5 | 津波警報・注意報 | `getTsunami()` |
| 6 | 北西太平洋津波 | `getNwPac()` |
| 8 | 火山情報 | `getVolcano()` |
| 9 | 降灰情報 | `getAshFall()` |
| 10 | 気象警報・注意報 | `getWeather()` |
| 11 | 洪水警報 | `getFlood()` |
| 12 | 台風情報 | `getTyphoon()` |
| 14 | 海上警報 | `getMarine()` |

繰り返し項目は原則として `entries[]` と `count` の組で持ちます。例外は `EewData`（`notification[]` と `notification_count`、および `region_bitmap` と `regionCount()` / `regionAt()`）、`HypocenterData`（`notification[]` と `notification_count`）、`TsunamiData`（`entries[]` に加えて `notification[]` と `notification_count`）、`VolcanoData`（`local_govs[]` と `lg_count`）、`AshFallData`（`entries_time[]` / `entries_code[]` / `entries_lg[]` の並行配列と `count`）です。`NankaiData` に繰り返し項目はありません。

```cpp
const SeismicData* s = mt43->getSeismic();
if (s) {
    for (uint8_t i = 0; i < s->count; ++i) {
        // s->entries[i] を処理する
    }
}
```

以下、型ごとのフィールドです。型は対応する `AZARAC_ENABLE_*` が1のときだけ定義されます。

### EewData（緊急地震速報）

| フィールド | 型 | 説明 |
|---|---|---|
| `long_period_lower` | `uint8_t` | 長周期地震動下限（3 bits） |
| `long_period_upper` | `uint8_t` | 長周期地震動上限（3 bits） |
| `notification[3]` | `uint16_t` | 防災気象情報通知（3 × 9 bits） |
| `notification_count` | `uint8_t` | 通知数 |
| `quake_time` | `TimeFields` | 発震時刻 |
| `depth` | `uint16_t` | 震源の深さ（km、コード値 = km） |
| `magnitude` | `uint8_t` | マグニチュード（×0.1） |
| `epicenter` | `uint16_t` | 震央地名コード |
| `intensity_lower` | `uint8_t` | 震度下限（4 bits） |
| `intensity_upper` | `uint8_t` | 震度上限（4 bits） |
| `region_bitmap[10]` | `uint8_t` | 予報区80区のビットマップ（bit i = 予報区i+1） |

予報区はビットマップのまま保持されているので、アクセサを使います。

- `regionCount()` … 対象予報区数
- `regionAt(i)` … 昇順i番目（0始まり）の予報区コード（1..80）。`i >= regionCount()` は0
- `isAssumedHypocenter()` … 仮定震源による発表なら `true` となる。仕様では `depth == 10` かつ `magnitude == 10` のときを仮定震源として扱う。この固定値は実際の震源深さやマグニチュードを示すものではない
- `addRegion(code)` … 予報区コード（1..80）を対象に追加する。範囲外は無視

### HypocenterData（震源情報）

| フィールド | 型 | 説明 |
|---|---|---|
| `notification[3]` | `uint16_t` | 防災気象情報通知（3 × 9 bits） |
| `notification_count` | `uint8_t` | 通知数 |
| `quake_time` | `TimeFields` | 発震時刻 |
| `depth` | `uint16_t` | 震源の深さ（km、コード値 = km） |
| `magnitude` | `uint8_t` | マグニチュード（×0.1） |
| `epicenter` | `uint16_t` | 震央地名コード |
| `coords` | `LatLon` | 震源位置 |

### SeismicData（震度情報）

| フィールド | 型 | 説明 |
|---|---|---|
| `quake_time` | `TimeFields` | 発震時刻 |
| `entries[16]` | `SeismicEntry` | 震度・地域の組 |
| `count` | `uint8_t` | エントリ数 |

`SeismicEntry` は `intensity_code`（震度コード）と `prefecture_code`（都道府県コード）の組です。

### NankaiData（南海トラフ地震）

| フィールド | 型 | 説明 |
|---|---|---|
| `info_code` | `uint8_t` | 情報コード |
| `text[18]` | `uint8_t` | 本文（1ページ分、生バイト） |
| `page` | `uint8_t` | このページの番号 |
| `total_page` | `uint8_t` | 総ページ数 |
| `report_month` / `report_day` / `report_hour` / `report_minute` | `uint8_t` | 受信した電文のreport_timeそのもの。集約キーの軸で、`event_time` と違って時刻解決の正規化を受けない |
| `aggregated_text_ptr` | `const char*` | 集約済み本文へのポインタ（下記の注意を参照） |
| `aggregated_len` | `uint16_t` | 集約済み本文の長さ |
| `is_aggregated` | `bool` | ページ集約が完了したかどうか |
| `truncated` | `bool` | ページ数上限で本文が打ち切られたかどうか |

`aggregated_text_ptr` はParser内部のバッファを指すポインタで、所有権はありません。有効なのは `feed()` が `true` を返した直後から、次に `feed()` か `reset()` を呼ぶまで、または `updateClock()` が時計の世代変更・大きな後退を検出して集約状態を破棄するまでです。内容はバッファの再利用で上書きされます。`Message` をコピーしてもポインタが複製されるだけで、実体は移りません。残したい場合は、その場でコピーするか `toJson()` で出してください。本文はプロトコルの生バイトで、UTF-8の妥当性は `toJson()` の `text_utf8` 出力でのみ保証されます（不正な並びはU+FFFDに置換）。
`Message` を手組みして `is_aggregated` を立てる場合は、`aggregated_text_ptr` が `aggregated_len` バイト以上読める範囲を指し、`toJson()` 等の利用が終わるまでその範囲が生存することを呼び出し側が保証してください。ライブラリ側はポインタの指す範囲の長さを検証できません（`aggregated_len` は上限へクランプするのみです）。`aggregated_len` が0のときは `aggregated_text_ptr` が `nullptr` でも構いません。

```cpp
if (parser.feed(b, msg)) {
    const Mt43Data* m = msg.getMt43();
    const NankaiData* n = m ? m->getNankai() : nullptr;
    if (n && n->is_aggregated) {
        if (n->aggregated_len > 0) {
            text.assign(n->aggregated_text_ptr, n->aggregated_len);  // ここでコピーする
        } else {
            text.clear();
        }
    }
}
```

集約の仕組み（追い出しやメモリの内訳）は [アーキテクチャ](architecture.md) の「NankaiPageBuffer」を参照してください。`examples/rtos_freertos` は、集約済みの南海トラフだけキューに載せず、そのタスクでJSON化してから送る実装例です。

### TsunamiData（津波警報・注意報）

| フィールド | 型 | 説明 |
|---|---|---|
| `warning_code` | `uint8_t` | 津波警報コード |
| `notification[3]` | `uint16_t` | 防災通知コード Co_1..Co_3（9 bit、0終端） |
| `notification_count` | `uint8_t` | 有効な通知コード数（最大3） |
| `entries[5]` | `TsunamiEntry` | 予報区ごとの組 |
| `count` | `uint8_t` | エントリ数 |

`notification` のラベルは定義表（EEW/震源と共有）が有効なときだけ解決します。非AVRの既定では有効、AVRプリセット（EEW/震源も無効）では `notifications[].label` が `null` になります。津波単独でも有効にするには `AZARAC_TSUNAMI_NOTIFICATION_LABELS=1` を指定してください。

`TsunamiEntry` のフィールドは `arrival_time_raw`（到達時刻の生コード、12 bits）、`arrival_time`（解決済みの到達時刻）、`height_code`（津波の高さコード、4 bits）、`region_code`（津波予報区コード、10 bits）です。

### NwPacTsunamiData（北西太平洋津波）

| フィールド | 型 | 説明 |
|---|---|---|
| `potential` | `uint8_t` | 津波発生可能性コード |
| `entries[5]` | `NwPacTsunamiEntry` | 地点ごとの組 |
| `count` | `uint8_t` | エントリ数 |

`NwPacTsunamiEntry` のフィールドは `arrival_time_raw`（12 bits）、`arrival_time`、`height_code`（9 bits）、`region_code`（7 bits）です。

### VolcanoData（火山情報）

| フィールド | 型 | 説明 |
|---|---|---|
| `ambiguity` | `uint8_t` | 活動時刻の曖昧さコード |
| `activity_time` | `TimeFields` | 活動時刻 |
| `warning_code` | `uint8_t` | 火山警報コード |
| `volcano_name` | `uint16_t` | 火山名コード |
| `local_govs[5]` | `uint32_t` | 対象の地方公共団体コード |
| `lg_count` | `uint8_t` | 団体コード数 |

### AshFallData（降灰情報）

| フィールド | 型 | 説明 |
|---|---|---|
| `activity_time` | `TimeFields` | 活動時刻 |
| `warning_type` | `uint8_t` | 降灰警報種別 |
| `volcano_name` | `uint16_t` | 火山名コード |
| `entries_time[4]` | `uint8_t` | 降灰予想時刻コード（要素ごと） |
| `entries_code[4]` | `uint8_t` | 降灰量コード（要素ごと） |
| `entries_lg[4]` | `uint32_t` | 対象の地方公共団体コード（要素ごと） |
| `count` | `uint8_t` | エントリ数 |

この型だけは並行配列で持ちます。`entries_time[i]` / `entries_code[i]` / `entries_lg[i]` が同じ対象の組です。

### WeatherData（気象警報・注意報）

| フィールド | 型 | 説明 |
|---|---|---|
| `warning_state` | `uint8_t` | 警報の状態コード |
| `entries[6]` | `WeatherEntry` | 地域ごとの組 |
| `count` | `uint8_t` | エントリ数 |

`WeatherEntry` は `sub_category`（警報サブカテゴリ）と `region_code`（気象予報区コード）の組です。

### FloodData（洪水警報）

| フィールド | 型 | 説明 |
|---|---|---|
| `entries[3]` | `FloodEntry` | 地域ごとの組 |
| `count` | `uint8_t` | エントリ数 |

`FloodEntry` は `warning_level`（洪水警報レベル）と `region_code`（洪水予報区コード）の組です。

### TyphoonData（台風情報）

| フィールド | 型 | 説明 |
|---|---|---|
| `reference_time` | `TimeFields` | 基準時刻 |
| `ref_type` | `uint8_t` | 参照時刻種別（1: Analysis、2: Estimate、3: Forecast） |
| `elapsed` | `uint8_t` | 経過時間（時間） |
| `number` | `uint8_t` | 台風番号 |
| `scale` | `uint8_t` | 大きさ（4 bits） |
| `intensity` | `uint8_t` | 強さ（4 bits） |
| `coords` | `LatLon` | 台風位置 |
| `pressure` | `uint16_t` | 中心気圧（hPa） |
| `max_wind` | `uint8_t` | 最大風速（m/s） |
| `max_gust` | `uint8_t` | 最大瞬間風速（m/s） |

### MarineData（海上警報）

| フィールド | 型 | 説明 |
|---|---|---|
| `entries[8]` | `MarineEntry` | 海域ごとの組 |
| `count` | `uint8_t` | エントリ数 |

`MarineEntry` は `warning_code`（海上警報コード）と `region_code`（海域コード）の組です。

## Mt44Data（MT=44 DCX/CAMF）

DCX/CAMFメッセージのデータ構造です。

| フィールド | 型 | 説明 |
|---|---|---|
| `service_kind` | `Mt44ServiceKind` | サービス種別 |
| `is_null_message` | `bool` | Null Messageフラグ |
| `sd` | `Mt44Sd` | 送信元情報（`sdmt` 1 bit、`sdm` 9 bits） |
| `camf` | `Mt44CamfRaw` | CAMFフィールド（生コード） |
| `onset_time` | `TimeFields` | ハザード発生日時 |
| `ex_kind` | `ExtendedKind` | 拡張部の種別 |
| `ex` | union | 拡張部。読み方は下記の「拡張部」 |
| `mt44_decoded` | `Mt44Decoded` | デコード済みの派生値。下記の「デコード済み」 |

### サービス種別（Mt44ServiceKind）

| 値 | 名称 | 説明 |
|---|---|---|
| `NullMessage` | Null Message | A1=0、A2=111、A3=0、かつ全CAMFフィールド（A4–A18）および拡張フィールドがゼロ |
| `LAlert` | L-Alert | A2=111、A3=1 |
| `JAlert` | J-Alert | A2=111、A3=2,3 |
| `LocalGovernment` | 地方自治体 | A2=111、A3=4 |
| `OutsideJapan` | 国外 | A2≠111 |
| `Unknown` | 不明 | 上記以外（A3=0、5–31を含む） |

### CAMFフィールド（Mt44CamfRaw）

| フィールド | 型 | ビット数 | 説明 |
|---|---|---|---|
| `a1` | `uint8_t` | 2 | メッセージ種別 |
| `a2` | `uint16_t` | 9 | 国/地域コード |
| `a3` | `uint8_t` | 5 | プロバイダID |
| `a4` | `uint8_t` | 7 | ハザード種別 |
| `a5` | `uint8_t` | 2 | 深刻度 |
| `a6` | `uint8_t` | 1 | 週コード |
| `a7` | `uint16_t` | 14 | 発生日時 |
| `a8` | `uint8_t` | 2 | ハザード継続時間 |
| `a9` | `uint8_t` | 1 | ライブラリ選択 |
| `a10` | `uint8_t` | 3 | ライブラリバージョン |
| `a11` | `uint16_t` | 10 | 国際/国内ライブラリコード |
| `a12` | `uint16_t` | 16 | 緯度コード |
| `a13` | `uint32_t` | 17 | 経度コード |
| `a14` | `uint8_t` | 5 | 長半径 |
| `a15` | `uint8_t` | 5 | 短半径 |
| `a16` | `uint8_t` | 6 | 方位角 |
| `a17` | `uint8_t` | 2 | 拡張フィールド種別 |
| `a18` | `uint16_t` | 15 | 拡張データ |

A17（拡張フィールド種別）の値によって、追加のフィールドが有効になります。

| A17値 | 名称 | 有効になるフィールド |
|---|---|---|
| 00 | B1: 主楕円の高精度化 | `b1_present` |
| 01 | B2: ハザード中心位置 | `b2_present`、`b2_c5`、`b2_c6` |
| 10 | B3: 第2楕円の定義 | `b3_present`、`b3_c7`、`b3_c8`、`b3_c9`、`b3_c10` |
| 11 | B4: 定量・詳細情報（D1–D36） | `b4_present` |

`b*_present` が `false` のとき、対応するフィールドの値は意味を持ちません。デコード済みの楕円や中心位置は `mt44_decoded` 側にあります（B1の反映もそちら）。

B4（A17=11）のDフィールド（D1〜D36）は、`Mt44CamfRaw` には `b4_present` しか残りません。個別の値はJSON出力のときに再計算されます。

```cpp
if (mt44->camf.b4_present) {
    // D1-D36 の値は azaraC::toJson(msg, out) で自動的に出力される
}
```

### 拡張部

拡張部はunionで、`ex_kind` がどの枝が有効かを示します。`ex_kind` が `None` のときは拡張部なしです。有効でない枝の値は未規定なので読まないでください。

| `ex_kind` | 枝 | フィールド |
|---|---|---|
| `LAlertOrLocal` | `ex.ex_lalert_local` | `ex1`（対象地域コード）、`ex2`〜`ex7`、`vn` |
| `JAlert` | `ex.ex_jalert` | `ex8`、`ex9`（都道府県ビットマップ、64 bits）、`ex10`、`vn` |
| `OutsideJapan` | `ex.ex_outside` | `ex11_raw[9]`（生バイト列）、`vn` |

```cpp
if (mt44->ex_kind == azaraC::ExtendedKind::JAlert) {
    uint64_t prefectures = mt44->ex.ex_jalert.ex9;
    // 都道府県ビットマップとして処理する
}
```

### デコード済み（Mt44Decoded）

生コードからは直接読めない派生値だけをまとめた構造体です。楕円の緯度経度や、B2の中心位置が物理量に変換されて入ります。

| フィールド | 型 | 説明 |
|---|---|---|
| `main_ellipse_present` | `bool` | 主楕円があるかどうか |
| `main_ellipse` | `DecodedEllipse` | 主楕円（B1の高精度化を反映済み） |
| `jalert_prefecture_mode` | `bool` | J-Alertの対象が都道府県単位かどうか |
| `b2_hazard_lat_microdeg` | `int32_t` | B2ハザード中心の緯度（microdegrees、×1,000,000） |
| `b2_hazard_lon_microdeg` | `int32_t` | B2ハザード中心の経度（microdegrees、×1,000,000） |
| `prefecture_positions[47]` | `uint8_t` | 対象都道府県の位置 |
| `prefecture_count` | `uint8_t` | 都道府県数 |
| `city_codes[4]` | `uint16_t` | 対象市町村コード |
| `city_code_count` | `uint8_t` | 市町村コード数 |
| `additional_area` | `DecodedAdditionalArea` | 第2楕円（B3）。`present`、`head_to_area`、`ellipse`（`DecodedEllipseCore`）を持つ |

`DecodedEllipse` は、`DecodedEllipseCore` の共通部にB1の分を足したものです。

```cpp
struct DecodedEllipse {
    int32_t lat_microdeg;              // 緯度（microdegrees、×1,000,000）
    int32_t lon_microdeg;              // 経度（microdegrees、×1,000,000）
    int32_t semi_major_m;              // 長半径（m、km の ×1,000）
    int32_t semi_minor_m;              // 短半径（m、km の ×1,000）
    int32_t azimuth_microdeg;           // 方位角（microdegrees、×1,000,000）
    int32_t b1_lat_offset_microdeg;    // B1 緯度オフセット（microdegrees）
    int32_t b1_lon_offset_microdeg;    // B1 経度オフセット（microdegrees）
    int32_t b1_refined_semi_major_m;   // B1 反映後の長半径（m）
    int32_t b1_refined_semi_minor_m;   // B1 反映後の短半径（m）
};
```

なお `service_kind`、`is_null_message`、B2中心の有無（`camf.b2_present`）、対象地域コード（`ex.ex_lalert_local.ex1`）は `Mt44Data` / `Mt44CamfRaw` 側の値そのものなので、`Mt44Decoded` には複製されていません。

## TimeFields / LatLon

日時を表す構造体です。

```cpp
struct TimeFields {
    uint8_t  month;      // 月（1-12、0 = 未解決）
    uint8_t  day;        // 日（1-31、0 = 未解決）
    uint8_t  hour;       // 時（0-23）
    uint8_t  minute;     // 分（0-59）
    uint32_t unix_time;  // UNIX 時刻（0 = 未解決）
};
```

緯度経度を度分秒で表す構造体です。

```cpp
struct LatLon {
    uint8_t  lat_ns;    // 北緯/南緯（0 = N、1 = S）
    uint8_t  lat_deg;   // 緯度（度、0-89）
    uint8_t  lat_min;   // 緯度（分、0-59）
    uint8_t  lat_sec;   // 緯度（秒、0-59）
    uint8_t  lon_ew;    // 東経/西経（0 = E、1 = W）
    uint16_t lon_deg;   // 経度（度、0-179）
    uint8_t  lon_min;   // 経度（分、0-59）
    uint8_t  lon_sec;   // 経度（秒、0-59）
};
```

## toJson

```cpp
void toJson(const Message& msg, Print& out);
size_t toJson(const Message& msg, char* buf, size_t len, size_t* required = nullptr);
```

`Message` をJSON形式で `out`（Serial、WiFiClient等）へ書き出します。JSONの形式そのものは [JSON出力仕様](json-formats.md) を参照してください。

バッファ版は `Print` を持たない呼び出し側（`String`、固定バッファ、独自の送信キュー）向けです。
`buf != nullptr` かつ `len > 0` なら必ずNUL終端し、入り切らない分は捨てます。バッファの外へは書きません。
戻り値は書き込んだバイト数（NULを除く）で、`buf != nullptr` かつ `len > 0` のとき `buf[戻り値] == '\0'` が成り立ちます。
`required` を渡すと、完全なJSONの長さ（NULを除く）が入ります。`required > 戻り値` なら切り詰められています（ちょうど収まった場合は等しくなります）。
`buf == nullptr` または `len == 0` でも `required` は埋まるので、長さだけを測れます。必要なバッファは `required + 1` バイトです。

```cpp
char json[512];
size_t need = 0;
size_t n = azaraC::toJson(msg, json, sizeof(json), &need);   // n == strlen(json)
if (need > n) {
    // 切り詰め: 完全なJSONには need + 1 バイト必要
}
```

スレッド安全性: ラベル用の共有バッファ（`AZARAC_FLASH_BUF_SIZE` の1本）を使うため、`toJson()` と定義テーブルの参照を、複数のタスクやスレッドから同時に行わないでください。FreeRTOSでは呼び出し側で排他します（`examples/rtos_freertos` の `printJson()` を参照）。

```cpp
azaraC::toJson(msg, Serial);
Serial.println();
```

### crc24q()

CRC-24Q（IS-QZSS-L1S-009 §4.1.1.3）を計算します。受信経路が使うのと同じ実装です。

```cpp
uint32_t crc24q(const uint8_t* data, uint16_t bit_len);
```

`data[0]` のMSBから `bit_len` ビットを処理し、24 bitのCRCを返します。
`bit_len == 0` は 0 を返します。それ以外では `data` に少なくとも `ceil(bit_len / 8)` バイトの読み出せる領域が必要です。
受信した `Message` の `crc24` は `Decoder` が入れた値なので通常は不要ですが、自前の電文生成（テスト送信器、リピータ）や、外部で組み立てた250 bitフレームの検証に使えます。

```cpp
static void setFrameBits(uint8_t* buf, uint16_t start, uint8_t len, uint32_t value) {
    for (uint8_t i = 0; i < len; ++i) {
        const uint16_t pos = start + len - 1 - i;
        const uint8_t mask = static_cast<uint8_t>(1u << (7 - (pos & 7)));
        if ((value >> i) & 1u) buf[pos >> 3] |= mask;
        else                   buf[pos >> 3] &= static_cast<uint8_t>(~mask);
    }
}

uint8_t bits[32] = {};
// ... 0..225 bit を組み立てる ...
uint32_t crc = azaraC::crc24q(bits, 226);
setFrameBits(bits, 226, 24, crc);   // 226..249 bit に CRC を置く
```

## コンパイル時設定

設定マクロの一覧は、この節の表が正です。指定はビルドフラグ（`-DAZARAC_...=...`、PlatformIOの `build_flags`、arduino-cliの `--build-property compiler.cpp.extra_flags=...`）で渡します。
スケッチ冒頭の `#define` はライブラリ側（別TU）で認識されず、`Parser` などのサイズがTU間でずれるため使えません。
定義は [`azaraC_config.h`](https://github.com/A-vrice/azaraC/tree/main/src/azaraC_config.h) にあります。

### 汎用

| マクロ | 既定 | 説明 |
|---|---|---|
| `AZARAC_DEDUP_SLOTS` | 512 | 重複判定表のエントリ数（`AZARAC_DEDUP_WAYS` の倍数、商は2の冪）。1エントリ8 B |
| `AZARAC_DEDUP_WAYS` | 8 | 表の連想度（1セットあたりのエントリ数）。大きいほどハッシュ衝突に強い |
| `AZARAC_DEDUP_WINDOW_MS` | 86400000 | 情報有効時間（ms）のフォールバック。カテゴリ別の配信終了条件（MT=43）とMT=44のA8由来の窓に無いカテゴリだけが使う |
| `AZARAC_ENABLE_DEDUP` | 1 | 0で重複排除を無効化。`DedupFilter` が状態を持たず常に「新規」を返し、`Parser` から `AZARAC_DEDUP_SLOTS × 8 B`（既定4 KB / AVR 512 B）が消える。同一情報の再放送もすべて受け取りたいロガー・冗長系・検証機向け。ただし南海トラフのページビットマップによる同一ページの抑制は残り、完成済み集合は保持中は再出力されない（完成から60秒超で失効し、全ページ再受信で改めて出力される） |
| `AZARAC_EXTERNAL_CLOCK` | 0 | 1で受信時刻（ms）の取得元を、利用側が定義する `extern "C" uint64_t azarac_now_ms(void)` に切り替える。WebAssembly版と、記録時刻でのログ再生向け |

### 言語選択

| マクロ | 既定 | 説明 |
|---|---|---|
| `AZARAC_LANG_JA` | 1 | 日本語ラベルを有効化 |
| `AZARAC_LANG_EN` | 0 | 英語ラベルを有効化 |

両方1のときは日本語を優先し、日本語の表が無い項目だけ英語になります。
ただし配列要素の汎用キーである `notifications[].label`、`regions[].label`、`prefectures[].label`、`cities[].label`、`local_govs[].label`、`entries[].region_label` は、両言語を有効にしても `_label_en` を併記せず `AZARAC_LANG_JA` 優先の単一出力になります。
南海トラフの `info_code_label` は日本語専用の表のみを持つため、`AZARAC_LANG_JA=0` の構成では `null` になります。
ラベルがJSONにどう出るかは [JSON出力仕様](json-formats.md) の「ラベルの言語選択」を参照してください。

### 受信ポリシー

| マクロ | 既定 | 説明 |
|---|---|---|
| `AZARAC_NMEA_STRICT_SVID` | 0 | `$QZQSM` の衛星 ID 受理範囲。0: 2 桁の 00–63、1: 53–63（PRN 181–191）、2: 仕様表の 55/56/57/58/61 のみ。0–2 以外は `#error` でコンパイルエラー |
| `AZARAC_NMEA_REJECT_NONZERO_PADDING` | 0 | 0: bit 250–255 の詰め物をマスクして受理、1: 非 0 なら拒否。63 桁 / 64 桁の両方の hex 表現に適用。CRC 被覆外の領域で、既定は実機互換を優先 |

重複排除を無効にしても CRC 検査や南海トラフのページ集約は残り、すべてのバイトや未完成ページが出力されるわけではありません。
南海トラフの完成済み複数ページ集合は、同じ集約バッファを保持している間、再受信しても出力しません。失効は最後の更新から **60 秒を超える**と起こります。未完成の集約では重複ページの再送でも更新時刻が進みますが、完成済み集合では構成で分かれます。`AZARAC_ENABLE_DEDUP=1` では重複ページでも更新時刻が進むため、再放送が続く限り失効しません。`AZARAC_ENABLE_DEDUP=0` では完成済み集合の更新時刻は重複ページで進まず、完成から60秒超で失効します。失効の判定は、次に同じ集約マネージャへページを追加したとき（`addPage`）に行われ、`getNankaiProgress()` は判定しません。`updateClock()` が集約状態を破棄するのは、時計の世代変更や大きな後退を検出したときだけです。失効後に全ページを再受信・再集約すると、`AZARAC_ENABLE_DEDUP=0` では再び出力されます。reset・時計補正によるクリアや、別事象によるバッファの追い出しでは、期限前でも集約状態が失われます。
各設定はライブラリを含む全翻訳単位に同じ値を指定してください（ビルドフラグ、または `azaraC_config.h`）。
`azaraC.h` は Arduino コアの `abs` / `min` / `max` マクロをヘッダの読み込み中だけ退避し、読み込み後に元の定義へ戻します。元々無いマクロは未定義のままです。`src/azaraC.h` 内で `ARDUINO >= 1` のときに `push_macro` より前で `<Arduino.h>` を取り込むため、`.cpp` ファイルでも include 順を問わず `abs` / `min` / `max` は保たれます。

### 災害カテゴリ選択

不要なカテゴリは、定義テーブルごとコンパイル対象から外してFlash使用量を減らせます。日本語表と英語表は、そのカテゴリを無効にすると両方とも除外されます（`AZARAC_LANG_EN` だけの英語専用表も含む）。

| マクロ | 既定 | 説明（カテゴリ） |
|---|---|---|
| `AZARAC_ENABLE_EEW` | 1 | 緊急地震速報（カテゴリ1） |
| `AZARAC_ENABLE_HYPOCENTER` | 1 | 震源情報（カテゴリ2） |
| `AZARAC_ENABLE_SEISMIC` | 1 | 震度情報（カテゴリ3） |
| `AZARAC_ENABLE_NANKAI` | 1 | 南海トラフ地震（カテゴリ4） |
| `AZARAC_ENABLE_TSUNAMI` | 1 | 津波警報（カテゴリ5） |
| `AZARAC_ENABLE_NW_PAC_TSUNAMI` | 1 | 北西太平洋津波（カテゴリ6） |
| `AZARAC_ENABLE_VOLCANO` | 1 | 火山情報（カテゴリ8） |
| `AZARAC_ENABLE_ASH_FALL` | 1 | 降灰情報（カテゴリ9） |
| `AZARAC_ENABLE_WEATHER` | 1 | 気象警報（カテゴリ10） |
| `AZARAC_ENABLE_FLOOD` | 1 | 洪水警報（カテゴリ11） |
| `AZARAC_ENABLE_TYPHOON` | 1 | 台風情報（カテゴリ12） |
| `AZARAC_ENABLE_MARINE` | 1 | 海上警報（カテゴリ14） |
| `AZARAC_ENABLE_DCX_CAMF` | 1 | DCX/CAMF全般（MT=44） |

DCRのカテゴリマクロ（12個）を0にすると、定義テーブルだけでなくpayload型そのもの（`EewData` / `SeismicData` / `TsunamiData` など全12型）と対応するgetterもコンパイル対象から外れます。`Mt43Data` のペイロード枠（`storage_size_`）は、残ったカテゴリのうち最大の `sizeof` まで小さくなります。
`AZARAC_ENABLE_DCX_CAMF=0` は別扱いで、`Mt44Data` 型と `getMt44()` は残り、`getMt44()` は常に `nullptr` を返します（型ガードではなく実行時無効化）。
無効にしたカテゴリの型を扱うコードはコンパイルエラーになるので、構成の違うビルドでコードを使い回す場合は `#if (AZARAC_ENABLE_EEW)` などで囲んでください（`examples/filter_by_category`、`examples/with_sntp` のEEWブロックを参照）。

### リソース制約・AVR関連

| マクロ | 既定 | 説明 |
|---|---|---|
| `AZARAC_NANKAI_MAX_PAGES` | 63（AVR: 4） | 南海トラフ1電文あたりの最大ページ数（仕様上の最大も63） |
| `AZARAC_NANKAI_BUFFERS` | 2（AVR: 1） | 同時に追跡できる南海トラフ事象の数。訓練（Rc=7）と実警報（Rc=2）の同時進行には2個必要で、RAMはホストで1個あたり約1.2 KB（`MAX_PAGES=63` 時）増える。RAMを優先する場合は1を指定する |
| `AZARAC_AVR_LARGE_FLASH` | 0 | `__AVR__` で1にすると `AZARAC_ENABLE_DCX_CAMF` の既定値が1になる。64 KiB超のFlashを持つAVRボードでDCX/CAMFを有効化する際に使う |
| `AZARAC_TSUNAMI_NOTIFICATION_LABELS` | 非AVR: 1（= `AZARAC_ENABLE_TSUNAMI`）/ AVR: 0 | 津波カテゴリだけで通知ラベルの表を有効にする。表はJA約5.8 KB / EN約5.2 KBでEEW/震源と共有され、EEWか震源が有効なら0でもラベルは出る。AVRで1にすると `AZARAC_FLASH_BUF_SIZE` が640 Bになる（Unoでは+576 B SRAM）。EEW/震源/このマクロが全て無効な構成ではコードのみで `label` は `null` |
| `AZARAC_FLASH_BUF_SIZE` | AVR: カテゴリ連鎖（既定64）/ 非AVR: 800 | ラベル引き当て用の共有RAMバッファ（バイト）。AVRでは有効カテゴリに応じて64 / 80 / 96 / 540 / 640 / 800に自動選択され（津波通知ラベルが有効なら640）、有効なカテゴリの最長ラベルを必ず収める（`make -C test bench` の `FLASH_BUF_OK` ゲート）。64未満は `static_assert` で拒否。非AVRでも分割ラベルの連結と長さ取得に使う。切り詰め位置がUTF-8の途中なら、不完全な末尾を捨てて境界まで戻す |
| `AZARAC_DEDUP_MT44_MAX_WINDOW_MS` | 300000 | MT=44の情報有効時間（ms）の上限。`__AVR__` のみ定義され、常にA8由来の窓（最短6時間）を置き換える。ホストは上限を設けずA8の窓をそのまま使う |
| `AZARAC_KEY_BUF_SIZE` | 36 | AVRでJSONのキーと固定値リテラルをFlashから書き出すときの、スタック上の一時バッファのバイト数。最長はキーの35 Bで、収まらないリテラルは `JsonKey` の生成時に `static_assert` でコンパイルエラーになる。非AVRではコピーは起きないが、長さの `static_assert` 検査には使われる |

AVRプリセット: `__AVR__` では `azaraC_config.h` のプリセットが効き、有効カテゴリはボードによらずSEISMIC/TSUNAMIのみになります。他の10カテゴリは大容量ボードでも既定は無効です（全部有効にするとライブラリだけで約250 KBになり、Arduino Megaの書込み上限253,952 Bには実スケッチが収まりません）。DCX/CAMFはオプトインで、`AZARAC_AVR_LARGE_FLASH=1` または `AZARAC_ENABLE_DCX_CAMF=1` で有効になります。プリセットの値とメモリ要件は [アーキテクチャ](architecture.md#メモリ設計) を参照してください。
AVRツールチェーンはlibstdc++ を含まないため、`src/internal/avr_std/` の最小シムが自動で適用され、APIは他のアーキテクチャと揃います。64 KiBを超えるFlashを持つAVRでのPROGMEMの扱いは [開発者ガイド](developer-guide.md) の「AVR開発」を参照してください。

## 南海トラフのページ集約

### getNankaiProgress()

```cpp
bool getNankaiProgress(const NankaiEventKey& key, NankaiProgress& out) const;
```

受信途中のものも含め、キーに合う保持中の集約があれば進捗を `out` にコピーし、`true` を返します。見つからなければ `false` を返し、`out` は変わりません。コピーした値は後続の `feed()` や `reset()` で変化しません。`AZARAC_ENABLE_NANKAI=0` のときは、このメソッドと2つの型はありません。

`NankaiProgress` の `received_count` は受信済みのページ数、`total_pages` は設定上限を適用した集約対象のページ数、`original_total_pages` は電文上のページ総数です。設定上限を超えた場合は `truncated` が `true` です。`isComplete()` は集約対象のページがそろったときに `true` になります。完了した本文は `feed()` が返す `Message` の南海トラフデータを参照してください。

キーは `NankaiEventKey{info_code, report_month, report_day, report_hour, report_minute, information_type, report_classification}` の順で作ります。時刻は正規化前の `report_time` の値を使います。`information_type`（発表 = 0 / 取消 = 2）と `report_classification`（実警報 = 2 / 訓練・試験 = 7）には受信した電文の値を指定してください。同じ情報系列・報告時刻でもこれらの値が違えば別事象です。

追い出しポリシーやメモリ使用量といった管理側の話は [アーキテクチャ](architecture.md) の「NankaiPageBuffer」を参照してください。

## カスタムフレーマ

組み込みのフレーマが対応していない受信機の形式は、フレーマを差し替えて扱えます。コンストラクタで渡したフレーマは呼び出し側の所有で、`Parser` は参照だけを持ちます。

```cpp
class IFramer {
public:
    virtual bool feed(uint8_t byte, Frame& out) = 0;
    virtual void reset() = 0;
    virtual ~IFramer() = default;
};
```

`Frame` は250 bitのフレーム本体と `svid` を持ちます。フレーム本体は `bits[32]`、MSB-firstで、末尾6 bitは詰め物です。`svid` はL1SのPRN（181–191）に寄せた値を入れてください。

```cpp
class MyFramer : public azaraC::IFramer {
public:
    bool feed(uint8_t byte, azaraC::Frame& out) override {
        // フレーミング処理
        // フレーム完成時: return true
        return false;
    }

    void reset() override {
        // 状態リセット
    }
};
```

## 関連ドキュメント

- [はじめに](getting-started.md)
- [アーキテクチャ](architecture.md)
- [開発者ガイド](developer-guide.md)
- [JSON出力仕様](json-formats.md)
