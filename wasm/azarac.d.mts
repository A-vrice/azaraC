/** azaraC の JSON 出力（docs/json-formats.md）。`data` の中身は災害種別ごとに異なる。 */
export interface AzaracMessage {
  schema_version: number;
  svid: number;
  msg_type: 43 | 44;
  crc24: string;
  /** 訓練・試験なら true、判定できなければ null */
  is_test: boolean | null;
  disaster_category?: number;
  disaster_category_label?: string | null;
  data?: Record<string, unknown>;
  [key: string]: unknown;
}

export interface Decoder {
  feed(data: Uint8Array | string, unixMs?: number): AzaracMessage[];
  reset(): void;
}

export function createDecoder(
  source: Response | BufferSource | WebAssembly.Module | Promise<Response | BufferSource | WebAssembly.Module>,
): Promise<Decoder>;
