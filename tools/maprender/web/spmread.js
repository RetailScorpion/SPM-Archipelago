// Reading Super Paper Mario's files in the browser: LZ10, U8 archives and TPL textures.
// Ports of tools/lz.py, spmfiles.py (read_u8, room_files) and gxtex.py; no Nintendo data is in here.

export function lz10(src) {
  if (src[0] !== 0x10) throw new Error(`not LZ10 (type byte 0x${src[0].toString(16)})`);
  let size = src[1] | src[2] << 8 | src[3] << 16, pos = 4;
  if (size === 0) { size = (src[4] | src[5] << 8 | src[6] << 16 | src[7] << 24) >>> 0; pos = 8; }
  const out = new Uint8Array(size);
  let o = 0;
  while (o < size) {
    const flags = src[pos++];
    for (let bit = 0; bit < 8 && o < size; bit++) {
      if (flags & (0x80 >> bit)) {
        const b1 = src[pos], b2 = src[pos + 1];
        pos += 2;
        let length = (b1 >> 4) + 3;
        const disp = ((b1 & 0xF) << 8 | b2) + 1;
        while (length-- > 0 && o < size) { out[o] = out[o - disp]; o++; }
      } else {
        out[o++] = src[pos++];
      }
    }
  }
  return out;
}

function cstr(bytes, off) {
  let end = off;
  while (bytes[end]) end++;
  return String.fromCharCode(...bytes.subarray(off, end));
}

// Files in a U8 archive, as {path: Uint8Array} (paths without the leading './')
export function readU8(data) {
  const dv = new DataView(data.buffer, data.byteOffset, data.byteLength);
  if (dv.getUint32(0) !== 0x55AA382D) throw new Error('not a U8 archive');
  const root = dv.getUint32(4), count = dv.getUint32(root + 8), strings = root + count * 12;
  const files = {}, ends = [], path = [];
  for (let i = 0; i < count; i++) {
    const e = root + i * 12, kind = data[e], nameOff = dv.getUint32(e) & 0xFFFFFF;
    const a = dv.getUint32(e + 4), b = dv.getUint32(e + 8), name = cstr(data, strings + nameOff);
    while (ends.length && ends[ends.length - 1] <= i) { ends.pop(); path.pop(); }
    if (kind === 1) { ends.push(b); path.push(name); }
    else files[[...path, name].filter(p => p !== '' && p !== '.').join('/')] = data.subarray(a, a + b);
  }
  return files;
}

// A room's files keyed relative to dvd/ ('map/he1_01/map.dat', 'bg/he1_01_02.tpl'), from its map/<file>.bin
// fetched under base (the disc's files/ folder). file: the map file the room loads (maps_us0.json; Chapter 6's
// gates share some), its contents renamed to the room's own name.
export async function roomFiles(base, room, file = room) {
  const res = await fetch(`${base}map/${file}.bin`);
  if (!res.ok) throw new Error(`map/${file}.bin: ${res.status}`);
  const files = readU8(lz10(new Uint8Array(await res.arrayBuffer())));
  const out = {};
  for (let [k, v] of Object.entries(files)) {
    if (k.startsWith('dvd/')) k = k.slice(4);
    out[file === room ? k : k.split(file).join(room)] = v;
  }
  return out;
}

// ---- TPL textures ----

const BLOCK = {0: [8, 8, 4], 1: [8, 4, 8], 2: [8, 4, 8], 3: [4, 4, 16], 4: [4, 4, 16], 5: [4, 4, 16],
               6: [4, 4, 32], 8: [8, 8, 4], 9: [8, 4, 8], 10: [4, 4, 16], 14: [8, 8, 4]};
const pad = (n, b) => Math.ceil(n / b) * b;

function rgb565(v, out, o) {
  const r = v >> 11 & 31, g = v >> 5 & 63, b = v & 31;
  out[o] = r << 3 | r >> 2; out[o + 1] = g << 2 | g >> 4; out[o + 2] = b << 3 | b >> 2; out[o + 3] = 255;
}
function rgb5a3(v, out, o) {
  if (v & 0x8000) {
    const r = v >> 10 & 31, g = v >> 5 & 31, b = v & 31;
    out[o] = r << 3 | r >> 2; out[o + 1] = g << 3 | g >> 2; out[o + 2] = b << 3 | b >> 2; out[o + 3] = 255;
  } else {
    const a = v >> 12 & 7;
    out[o] = (v >> 8 & 15) * 17; out[o + 1] = (v >> 4 & 15) * 17; out[o + 2] = (v & 15) * 17;
    out[o + 3] = a << 5 | a << 2 | a >> 1;
  }
}
function ia8(v, out, o) {
  const i = v & 0xFF;
  out[o] = out[o + 1] = out[o + 2] = i; out[o + 3] = v >> 8;
}
const COLOR16 = {0: ia8, 1: rgb565, 2: rgb5a3};

function decodeCmpr(d, off, w, h) {
  const out = new Uint8ClampedArray(w * h * 4), pal = new Int32Array(16);
  const tmp = new Uint8Array(4);
  let p = off;
  for (let ty = 0; ty < pad(h, 8); ty += 8) for (let tx = 0; tx < pad(w, 8); tx += 8)
    for (let sb = 0; sb < 4; sb++, p += 8) {
      const c0 = d[p] << 8 | d[p + 1], c1 = d[p + 2] << 8 | d[p + 3];
      rgb565(c0, tmp, 0); for (let c = 0; c < 4; c++) pal[c] = tmp[c];
      rgb565(c1, tmp, 0); for (let c = 0; c < 4; c++) pal[4 + c] = tmp[c];
      for (let c = 0; c < 3; c++) {
        const a = pal[c], b = pal[4 + c];
        pal[8 + c] = c0 > c1 ? Math.floor((2 * a + b) / 3) : Math.floor((a + b) / 2);
        pal[12 + c] = c0 > c1 ? Math.floor((a + 2 * b) / 3) : 0;
      }
      pal[11] = 255; pal[15] = c0 > c1 ? 255 : 0;
      const bx = tx + (sb & 1) * 4, by = ty + (sb >> 1) * 4;
      for (let y = 0; y < 4; y++) {
        const bits = d[p + 4 + y];
        for (let x = 0; x < 4; x++) {
          const X = bx + x, Y = by + y;
          if (X >= w || Y >= h) continue;
          const idx = bits >> (6 - 2 * x) & 3, o = (Y * w + X) * 4;
          for (let c = 0; c < 4; c++) out[o + c] = pal[idx * 4 + c];
        }
      }
    }
  return out;
}

export function decodeImage(d, off, w, h, fmt, pal = null) {
  if (fmt === 14) return decodeCmpr(d, off, w, h);
  const [bw, bh, bpp] = BLOCK[fmt] || (() => { throw new Error(`unknown texture format ${fmt}`); })();
  const out = new Uint8ClampedArray(w * h * 4);
  const pw = pad(w, bw), ph = pad(h, bh);
  let i = 0;  // pixel number in storage order
  for (let by = 0; by < ph; by += bh) for (let bx = 0; bx < pw; bx += bw) {
    if (fmt === 6) {  // RGBA8: a 4x4 block is 32 bytes of AR pairs, then 32 of GB pairs
      const p = off + i * 4;
      for (let j = 0; j < 16; j++) {
        const X = bx + (j & 3), Y = by + (j >> 2);
        if (X < w && Y < h) {
          const o = (Y * w + X) * 4;
          out[o] = d[p + 2 * j + 1]; out[o + 1] = d[p + 32 + 2 * j]; out[o + 2] = d[p + 33 + 2 * j]; out[o + 3] = d[p + 2 * j];
        }
      }
      i += 16;
      continue;
    }
    for (let y = 0; y < bh; y++) for (let x = 0; x < bw; x++, i++) {
      const X = bx + x, Y = by + y;
      if (X >= w || Y >= h) continue;
      const o = (Y * w + X) * 4;
      let v;
      if (bpp === 4) v = d[off + (i >> 1)] >> ((i & 1) ? 0 : 4) & 15;
      else if (bpp === 8) v = d[off + i];
      else v = d[off + 2 * i] << 8 | d[off + 2 * i + 1];
      switch (fmt) {
        case 0: out[o] = out[o + 1] = out[o + 2] = out[o + 3] = v * 17; break;
        case 1: out[o] = out[o + 1] = out[o + 2] = out[o + 3] = v; break;
        case 2: out[o] = out[o + 1] = out[o + 2] = (v & 15) * 17; out[o + 3] = (v >> 4) * 17; break;
        case 3: ia8(v, out, o); break;
        case 4: rgb565(v, out, o); break;
        case 5: rgb5a3(v, out, o); break;
        default: {  // 8, 9, 10: palette indices
          const k = Math.min(fmt === 10 ? v & 0x3FFF : v, pal.length / 4 - 1) * 4;
          out[o] = pal[k]; out[o + 1] = pal[k + 1]; out[o + 2] = pal[k + 2]; out[o + 3] = pal[k + 3];
        }
      }
    }
  }
  return out;
}

// [{width, height, format, wrap_s, wrap_t, rgba (Uint8ClampedArray, top row first)}]
export function decodeTpl(data) {
  const dv = new DataView(data.buffer, data.byteOffset, data.byteLength);
  if (dv.getUint32(0) !== 0x0020AF30) throw new Error('not a TPL');
  const count = dv.getUint32(4), table = dv.getUint32(8), out = [];
  for (let i = 0; i < count; i++) {
    const ih = dv.getUint32(table + 8 * i), ph = dv.getUint32(table + 8 * i + 4);
    const h = dv.getUint16(ih), w = dv.getUint16(ih + 2), fmt = dv.getUint32(ih + 4), doff = dv.getUint32(ih + 8);
    let pal = null;
    if (ph) {
      const n = dv.getUint16(ph), pfmt = dv.getUint32(ph + 4), poff = dv.getUint32(ph + 8);
      pal = new Uint8ClampedArray(n * 4);
      for (let k = 0; k < n; k++) COLOR16[pfmt](dv.getUint16(poff + 2 * k), pal, k * 4);
    }
    out.push({width: w, height: h, format: fmt, wrap_s: dv.getUint32(ih + 12), wrap_t: dv.getUint32(ih + 16),
              rgba: decodeImage(data, doff, w, h, fmt, pal)});
  }
  return out;
}
