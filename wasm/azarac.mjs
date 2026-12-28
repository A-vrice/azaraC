// azarac.wasm の JavaScript ラッパー。ブラウザと Node.js の両方で動く。
// 例: const decoder = await createDecoder(fetch(new URL("./dist/azarac.wasm", import.meta.url)));

/**
 * @param source `.wasm` の `Response`（Promise 可）、バイト列、またはコンパイル済みの `WebAssembly.Module`
 */
export async function createDecoder(source) {
  const input = await source;
  let module = input;
  const tag = Object.prototype.toString.call(input);
  if (tag !== "[object WebAssembly.Module]") {
    const isResponse =
      tag === "[object Response]" ||
      (input !== null && typeof input === "object" && typeof input.arrayBuffer === "function" && typeof input.ok === "boolean");
    if (isResponse && !input.ok) throw new Error(`failed to load azarac.wasm: HTTP ${input.status}`);
    // compileStreaming は Content-Type が application/wasm でないサーバーで失敗するため使わない。
    module = await WebAssembly.compile(isResponse ? await input.arrayBuffer() : input);
  }
  return new Decoder(await WebAssembly.instantiate(module, {}));
}

class Decoder {
  #wasm;
  #input;
  #outputPtr;
  #text = new TextDecoder("utf-8", { fatal: true });
  #encoder = new TextEncoder();

  constructor(instance) {
    this.#wasm = instance.exports;
    this.#wasm._initialize();
    // メモリは伸長しない（ヒープを使わない）ので、ビューは作り直さなくてよい。
    this.#input = new Uint8Array(this.#wasm.memory.buffer, this.#wasm.azarac_input(), this.#wasm.azarac_input_capacity());
    this.#outputPtr = this.#wasm.azarac_output();
  }

  /**
   * 受信データ（UBX / NMEA）を渡し、成立した新規の電文を受信順に返す。電文の途中で区切って渡してよい。
   * 複数の受信機のデータを 1 つの Decoder に混ぜるときは、電文の境界で区切ること。
   * @param data バイト列、または NMEA の文字列
   * @param unixMs 受信時刻（UNIX ミリ秒）。記録したログの再生では記録時刻を渡す。重複排除・南海トラフ集約の期限と、年の無い発表時刻の解決に使う。
   *   省略すると現在時刻を使い、期限は端末時計の補正に影響されない単調時計で測る
   */
  feed(data, unixMs) {
    // timeOrigin を足して UNIX 時刻の近くに揃え、unixMs の有無が混ざっても起点が飛ばないようにする。
    // null は記録時刻の欠落とみなし、省略扱いにせず下の検査で拒否する。
    const elapsedMs = unixMs === undefined ? performance.timeOrigin + performance.now() : unixMs;
    if (unixMs === undefined) unixMs = Date.now();
    if (!Number.isFinite(unixMs) || unixMs < 0 || unixMs >= 2 ** 32 * 1000) {
      throw new RangeError(`invalid unixMs: ${unixMs}`);
    }
    const bytes = typeof data === "string" ? this.#encoder.encode(data) : data;
    if (!(ArrayBuffer.isView(bytes) && Object.prototype.toString.call(bytes) === "[object Uint8Array]")) {
      throw new TypeError("data must be a Uint8Array or a string");
    }

    this.#wasm.azarac_set_clock(elapsedMs);
    const reportUnix = Math.floor(unixMs / 1000);
    const messages = [];
    for (let start = 0; start < bytes.length; start += this.#input.length) {
      const chunk = bytes.subarray(start, start + this.#input.length);
      this.#input.set(chunk);
      for (let used = 0; used < chunk.length;) {
        const remaining = chunk.length - used;
        const consumed = this.#wasm.azarac_feed(used, remaining, reportUnix);
        if (!(consumed > 0 && consumed <= remaining)) {
          throw new Error(`azarac_feed returned invalid byte count: ${consumed} (remaining: ${remaining})`);
        }
        used += consumed;
        const length = this.#wasm.azarac_take_json();
        if (length < 0) throw new Error("azaraC output buffer is too small");
        if (length > 0) {
          const json = new Uint8Array(this.#wasm.memory.buffer, this.#outputPtr, length);
          messages.push(JSON.parse(this.#text.decode(json)));
        }
      }
    }
    return messages;
  }

  /** 受信途中のデータと、重複排除・南海トラフ集約の履歴を破棄する。 */
  reset() {
    this.#wasm.azarac_reset();
  }
}
