// WASM 版の検証。
//   wasm/build.sh && node --test wasm/test/wasm.test.mjs
// 1. 同じ入力と同じ時計を与えたネイティブ版（reference.cpp）と出力が一致すること
// 2. ネイティブ版と共通の誤りも落とせるよう、期待値を直接書いた挙動の確認
import assert from "node:assert/strict";
import { execFileSync, spawnSync } from "node:child_process";
import { mkdtempSync, readFileSync, readdirSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath } from "node:url";
import { runInNewContext } from "node:vm";

import { createDecoder } from "../azarac.mjs";

const root = fileURLToPath(new URL("../../", import.meta.url));
const wasm = readFileSync(process.env.AZARAC_WASM ?? join(root, "wasm/dist/azarac.wasm"));
const T0 = Date.UTC(2026, 11, 24, 1, 0, 0);
const MINUTE = 60_000;

const vectors = (name) => JSON.parse(readFileSync(join(root, `test/data/${name}_vectors.json`), "utf8")).map((v) => v.nmea);
const dcr = vectors("dcr");
const dcx = vectors("dcx");
const nankai = vectors("nankai");
const bytes = (text) => new TextEncoder().encode(text);
const EEW = dcr[0];

let work;
let referenceBin;
before(() => {
  work = mkdtempSync(join(tmpdir(), "azarac-wasm-"));
  referenceBin = join(work, "reference");
  const sources = ["src", ...readdirSync(join(root, "src"), { withFileTypes: true }).filter((e) => e.isDirectory()).map((e) => `src/${e.name}`)]
    .flatMap((dir) => readdirSync(join(root, dir)).filter((f) => f.endsWith(".cpp")).map((f) => join(root, dir, f)));
  execFileSync(process.env.CXX ?? "g++", [
    "-std=c++17", "-O2", "-DARDUINO=0", "-DAZARAC_EXTERNAL_CLOCK=1", ...(process.env.AZARAC_FLAGS?.split(" ").filter(Boolean) ?? []),
    `-I${root}src`, join(root, "wasm/test/reference.cpp"), ...sources, "-o", referenceBin,
  ], { stdio: "inherit" });
});
after(() => rmSync(work, { recursive: true, force: true }));

function native(events) {
  const parts = events.flatMap(([unixMs, data]) => {
    const head = Buffer.alloc(12);
    head.writeDoubleLE(unixMs, 0);
    head.writeUInt32LE(data.length, 8);
    return [head, data];
  });
  const result = spawnSync(referenceBin, { input: Buffer.concat(parts), maxBuffer: 1 << 30 });
  assert.equal(result.status, 0, result.stderr.toString());
  const batches = [[]];
  for (const line of result.stdout.toString("utf8").split("\n").slice(0, -1)) {
    if (line === "") batches.push([]);
    else batches.at(-1).push(JSON.parse(line));
  }
  return batches.slice(0, -1);
}

// 一致を確かめ、成立した電文の数を返す。呼び出し側は、入力が実際に復号へ届いたことを件数で確かめる。
async function assertSameAsNative(events) {
  const decoder = await createDecoder(wasm);
  const actual = events.map(([unixMs, data]) => decoder.feed(data, unixMs));
  const expected = native(events);
  assert.equal(actual.length, expected.length);
  for (let i = 0; i < actual.length; i++) assert.deepEqual(actual[i], expected[i], `event ${i}`);
  return actual.flat().length;
}

// 再現できる疑似乱数（mulberry32）
function random(seed) {
  return (n) => {
    seed = (seed + 0x6d2b79f5) | 0;
    let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) % n;
  };
}

function crc24q(message, bits) {
  let crc = 0;
  for (let i = 0; i < bits; i++) {
    const bit = (message[i >> 3] >> (7 - (i & 7))) & 1;
    const top = (crc >>> 23) & 1;
    crc = (crc << 1) & 0xffffff;
    if (top ^ bit) crc ^= 0x864cfb;
  }
  return crc;
}

// 本文のビットを壊し、CRC と NMEA チェックサムを付け直す。CRC で落ちず、デコーダの奥まで届く。
function mutate(sentence, rand) {
  const [, svid, hex] = /^\$QZQSM,(\d+),([0-9A-F]{63})/i.exec(sentence);
  const message = Buffer.from(`${hex}0`, "hex");
  for (let n = 1 + rand(10); n > 0; n--) {
    const bit = 14 + rand(226 - 14);
    message[bit >> 3] ^= 0x80 >> (bit & 7);
  }
  const crc = crc24q(message, 226);
  for (let i = 0; i < 24; i++) {
    const at = 226 + i;
    const mask = 0x80 >> (at & 7);
    message[at >> 3] = (message[at >> 3] & ~mask) | ((crc >>> (23 - i)) & 1 ? mask : 0);
  }
  const body = `QZQSM,${svid},${message.toString("hex").slice(0, 63).toUpperCase()}`;
  const sum = bytes(body).reduce((a, b) => a ^ b, 0);
  return `$${body}*${sum.toString(16).toUpperCase().padStart(2, "0")}\r\n`;
}

test("import は 0 個", async () => {
  assert.deepEqual(WebAssembly.Module.imports(await WebAssembly.compile(wasm)), []);
});

test("差分: 参照ベクタ", async () => {
  const events = [...dcr, ...dcx, ...nankai].map((s, i) => [T0 + i * 1000, bytes(`${s}\r\n`)]);
  assert.ok(await assertSameAsNative(events) >= 100);
});

test("差分: fuzz コーパス（UBX を含む）", async () => {
  const dir = join(root, "test/fuzz/corpus");
  const names = readdirSync(dir).sort();
  assert.ok(names.some((n) => n.startsWith("ubx")), "UBX の入力が無い");
  // 窓を越える間隔で渡し、重複排除で大半が消えるのを避ける。
  const events = names.map((n, i) => [T0 + i * 25 * 60 * MINUTE, readFileSync(join(dir, n))]);
  assert.ok(await assertSameAsNative(events) >= 200);
});

test("差分: CRC を付け直した変異電文、任意の区切り、前後する時計", async () => {
  const rand = random(20261225);
  const seeds = [...dcr, ...dcx, ...nankai];
  const stream = Buffer.from(Array.from({ length: 20_000 }, () => mutate(seeds[rand(seeds.length)], rand)).join(""));
  const events = [];
  let clock = T0;
  for (let at = 0; at < stream.length;) {
    const size = 1 + rand(rand(20) === 0 ? 9000 : 200);
    clock += rand(50) === 0 ? 3 * 60 * MINUTE : rand(50) === 1 ? -rand(20_000) : rand(3000);
    events.push([clock, stream.subarray(at, at + size)]);
    at += size;
  }
  assert.ok(await assertSameAsNative(events) >= 5_000);
});

test("訓練の緊急地震速報を日本語ラベル付きで返す", async () => {
  const [message, ...rest] = (await createDecoder(wasm)).feed(`${EEW}\r\n`, T0);
  assert.deepEqual(rest, []);
  assert.equal(message.svid, 186);
  assert.equal(message.msg_type, 43);
  assert.equal(message.disaster_category_label, "緊急地震速報");
  assert.equal(message.report_classification_label, "訓練/試験");
  assert.equal(message.is_test, true);
});

test("発表時刻の年は、渡した時刻から決まる", async () => {
  // この電文の発表時刻は 3月7日 04:00 UTC。
  for (const year of [2025, 2026]) {
    const reported = Date.UTC(year, 2, 7, 4, 0, 0);
    const [message] = (await createDecoder(wasm)).feed(`${EEW}\r\n`, reported + 5_000);
    assert.equal(message.report_time.unix, reported / 1000);
  }
});

test("重複排除は渡した時刻だけで進む", async () => {
  // 緊急地震速報の有効時間は 5 分。
  const decoder = await createDecoder(wasm);
  const count = (unixMs) => decoder.feed(`${EEW}\r\n`, unixMs).length;
  assert.equal(count(T0), 1);
  assert.equal(count(T0 + 1 * MINUTE), 0);
  assert.equal(count(T0 + 30 * MINUTE), 1);
  decoder.reset();
  assert.equal(count(T0 + 30 * MINUTE), 1);
});

test("Decoder ごとに状態が独立している", async () => {
  const module = await WebAssembly.compile(wasm);
  const [a, b] = [await createDecoder(module), await createDecoder(module)];
  assert.equal(a.feed(`${EEW}\r\n`, T0).length, 1);
  assert.equal(b.feed(`${EEW}\r\n`, T0).length, 1);
});

test("入力バッファより長いデータから、電文をすべて順に返す", async () => {
  const unique = [...new Set([...dcr, ...dcx])].map((s) => `${s}\r\n`);
  const text = unique.join("$GNRMC,,V,,,,,,,,,,N*4D\r\n".repeat(20));
  assert.ok(text.length > 3 * 4096);
  const oneByOne = await createDecoder(wasm);
  const expected = unique.flatMap((s) => oneByOne.feed(s, T0));
  assert.ok(expected.length > 20);
  assert.deepEqual((await createDecoder(wasm)).feed(text, T0), expected);
});

test("不正な引数を拒否する", async () => {
  const decoder = await createDecoder(wasm);
  for (const unixMs of [NaN, -1, Infinity, 2 ** 32 * 1000]) assert.throws(() => decoder.feed("", unixMs), RangeError);
  assert.throws(() => decoder.feed([1, 2, 3], T0), TypeError);
});

test("HTTP エラーの応答を拒否する", async () => {
  await assert.rejects(createDecoder(new Response("not found", { status: 404 })), /HTTP 404/);
  assert.equal((await createDecoder(new Response(wasm))).feed(`${EEW}\r\n`, T0).length, 1);
});

// 指定した body を azarac_feed(offset, remaining, reportUnix) として返す最小の WASM モジュール。
function makeStubWasm(feedBody) {
  const leb = (n) => {
    const out = [];
    do { out.push((n & 0x7f) | (n >= 0x80 ? 0x80 : 0)); n >>>= 7; } while (n > 0);
    return out;
  };
  const sec = (id, body) => [id, ...leb(body.length), ...body];
  const str = (s) => [...leb(s.length), ...Buffer.from(s, "ascii")];
  const exp = (name, kind, index) => [...str(name), kind, index];
  const func = (body) => {
    const inner = [0x00, ...body, 0x0b];
    return [...leb(inner.length), ...inner];
  };
  // types: 0: ()->(), 1: ()->i32, 2: (f64)->(), 3: (i32,i32,i32)->i32
  const typeSec = sec(0x01, [
    4,
    0x60, 0, 0,
    0x60, 0, 1, 0x7f,
    0x60, 1, 0x7c, 0,
    0x60, 3, 0x7f, 0x7f, 0x7f, 1, 0x7f,
  ]);
  // funcs: 0:_initialize, 1:azarac_input, 2:azarac_input_capacity, 3:azarac_output, 4:azarac_set_clock, 5:azarac_feed, 6:azarac_take_json, 7:azarac_reset
  const funcSec = sec(0x03, [8, 0, 1, 1, 1, 2, 3, 1, 0]);
  const memSec = sec(0x05, [1, 0x00, 1]);
  const exportSec = sec(0x07, [
    9,
    ...exp("memory", 0x02, 0),
    ...exp("_initialize", 0x00, 0),
    ...exp("azarac_input", 0x00, 1),
    ...exp("azarac_input_capacity", 0x00, 2),
    ...exp("azarac_output", 0x00, 3),
    ...exp("azarac_set_clock", 0x00, 4),
    ...exp("azarac_feed", 0x00, 5),
    ...exp("azarac_take_json", 0x00, 6),
    ...exp("azarac_reset", 0x00, 7),
  ]);
  const codeSec = sec(0x0a, [
    8,
    ...func([]),
    ...func([0x41, 0x00]),
    ...func([0x41, 0x10]),
    ...func([0x41, 0x00]),
    ...func([]),
    ...func(feedBody),
    ...func([0x41, 0x00]),
    ...func([]),
  ]);
  return new Uint8Array([0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, ...typeSec, ...funcSec, ...memSec, ...exportSec, ...codeSec]);
}

test("azarac_feed が不正な消費バイト数を返したら Error を送出する", async () => {
  const cases = [
    ["0", [0x41, 0x00]],
    ["-1", [0x41, 0x7f]],
    ["remaining + 1", [0x20, 0x01, 0x41, 0x01, 0x6a]],
  ];
  for (const [label, feedBody] of cases) {
    const decoder = await createDecoder(makeStubWasm(feedBody));
    assert.throws(() => decoder.feed("a", T0), Error, `case: ${label}`);
  }
});

test("reference.cpp が unix_ms の正常境界を受け入れ異常値を終了コード 4 で拒否する", () => {
  const run = (unixMs) => {
    const head = Buffer.alloc(12);
    head.writeDoubleLE(unixMs, 0);
    head.writeUInt32LE(0, 8);
    return spawnSync(referenceBin, { input: head });
  };
  for (const unixMs of [0, 4294967295999]) {
    assert.equal(run(unixMs).status, 0, `expected status 0 for unixMs=${unixMs}`);
  }
  for (const unixMs of [NaN, -1, Infinity, 4294967296000]) {
    assert.equal(run(unixMs).status, 4, `expected status 4 for unixMs=${unixMs}`);
  }
});

test("受信時刻を省略したときは、端末時計の補正で履歴を失わない", async (t) => {
  for (const jump of [-3_600_000, -5_000, 5_000, 3_600_000]) {
    const decoder = await createDecoder(wasm);
    let now = T0;
    const clock = t.mock.method(Date, "now", () => now);
    const messages = [];
    assert.equal(decoder.feed(`${EEW}\r\n`).length, 1);
    nankai.forEach((page, i) => {
      if (i === 1) now += jump;
      messages.push(...decoder.feed(`${page}\r\n`));
    });
    assert.equal(messages.length, 1, `jump ${jump}: 南海トラフの集約`);
    assert.deepEqual(decoder.feed(`${EEW}\r\n`), [], `jump ${jump}: 重複排除`);
    clock.mock.restore();
  }
});

test("別の realm で作られた Module とバイト列を受け付ける", async () => {
  const foreign = runInNewContext("({ WebAssembly, Uint8Array })");
  const module = new foreign.WebAssembly.Module(foreign.Uint8Array.from(wasm));
  const data = foreign.Uint8Array.from(bytes(`${EEW}\r\n`));
  assert.ok(!(module instanceof WebAssembly.Module) && !(data instanceof Uint8Array));
  assert.equal((await createDecoder(module)).feed(data, T0).length, 1);
});

test("受信時刻の null は省略とみなさず拒否する", async () => {
  const decoder = await createDecoder(wasm);
  assert.throws(() => decoder.feed(`${EEW}\r\n`, null), RangeError);
  assert.equal(decoder.feed(`${EEW}\r\n`, undefined).length, 1);
});

test("空入力でも時刻の後退で履歴を破棄する", async () => {
  const decoder = await createDecoder(wasm);
  assert.equal(decoder.feed(`${EEW}\r\n`, T0).length, 1);
  assert.deepEqual(decoder.feed("", T0 - 5_000), []);
  assert.equal(decoder.feed(`${EEW}\r\n`, T0 + 1).length, 1);
});
