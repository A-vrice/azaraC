# azaraC WebAssembly版

azaraCをWebAssemblyへコンパイルし、ブラウザやNode.jsで災危通報を復号します。
復号はすべて端末内で完結します。

npmには公開していません。APIは予告なく変わることがあります。

## ビルド

```bash
pip install -r wasm/requirements.txt   # Zig（clang + libc++）
wasm/build.sh                          # wasm/dist/azarac.wasm（日本語ラベル）
wasm/build.sh -DAZARAC_LANG_EN=1       # 日英併記
```

追加の引数はコンパイラへ渡ります。使えるマクロは[APIリファレンス](../docs/api-reference.md#コンパイル時設定)を参照してください。

## 使い方

```js
import { createDecoder } from "./azarac.mjs";

const decoder = await createDecoder(fetch(new URL("./dist/azarac.wasm", import.meta.url)));
const received = "$QZQSM,58,9AAF899C80000324000039000548C5E2C000000003DFF8001C000012FE4B0FC*7F\r\n"; // Uint8Arrayも可
for (const message of decoder.feed(received)) {
  // is_testは true（訓練・試験）/ false（通常）/ null（判定できない）。nullを本物の警報として扱わないこと。
  const kind = message.is_test === null ? "判定不能" : message.is_test ? "訓練" : "通常";
  console.log(kind, message.disaster_category_label, message.data);
}
```

Node.jsの `fetch` はローカルファイルを読めないため、バイト列を渡します。

```js
import { readFile } from "node:fs/promises";

const decoder = await createDecoder(readFile(new URL("./dist/azarac.wasm", import.meta.url)));
```

- `feed(data, unixMs)` はUBXまたはNMEAのデータを受け取り、新しく成立した電文を配列で返します。電文の途中で区切って渡せます。
- `unixMs` は受信時刻です。リアルタイムの受信では省略してください。省略すると、重複排除と南海トラフ集約の期限を、端末時計の補正に影響されない単調時計で測ります。`Date.now()` を渡すと、時計の補正で履歴が失われることがあります。
- 記録したログを再生するときは、`unixMs` に記録時の時刻を渡してください。履歴の期限と、年の無い発表時刻の解決に使います。リアルタイムの受信とログの再生では、`Decoder` を分けてください。時刻が1秒を超えて戻ると履歴を破棄します。
- 複数の受信機のデータを1つの `Decoder` に混ぜるときは、電文の境界で区切ってください。
- 戻り値の形は[JSON出力仕様](../docs/json-formats.md)と同じです。

## テスト

```bash
wasm/build.sh
node --test wasm/test/wasm.test.mjs
```

同じ入力と時計を与えたネイティブ版と、出力を突き合わせます。g++とNode.js 22以降が必要です。
