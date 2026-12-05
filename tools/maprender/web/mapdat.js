// Parser for SPM world models (dvd/map/<room>/map.dat, "ver1.02"): a port of mapdat.py (which follows
// noclip.website's PaperMarioTTYD/world.ts). Flat triangle meshes in world space, one per (node, material).
// Matrices are row-major arrays: 4x4 for nodes (16 numbers), 3x3 for textures (9).

export const OPAQUE = 0, ALPHA_TEST = 1, BLEND = 2;

const rad = a => a * Math.PI / 180;

function mul4(a, b) {
  const o = new Float64Array(16);
  for (let r = 0; r < 4; r++) for (let c = 0; c < 4; c++) {
    let s = 0;
    for (let k = 0; k < 4; k++) s += a[r * 4 + k] * b[k * 4 + c];
    o[r * 4 + c] = s;
  }
  return o;
}
function mul3(a, b) {
  const o = new Float64Array(9);
  for (let r = 0; r < 3; r++) for (let c = 0; c < 3; c++) {
    let s = 0;
    for (let k = 0; k < 3; k++) s += a[r * 3 + k] * b[k * 3 + c];
    o[r * 3 + c] = s;
  }
  return o;
}
const IDENTITY = Float64Array.of(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1);

// Model matrix T * Rz * Ry * Rx * S (rotation in degrees)
function srt(s, r, t) {
  const [cx, sx, cy, sy, cz, sz] = [Math.cos(rad(r[0])), Math.sin(rad(r[0])), Math.cos(rad(r[1])),
                                    Math.sin(rad(r[1])), Math.cos(rad(r[2])), Math.sin(rad(r[2]))];
  const Rx = [1, 0, 0, 0, cx, -sx, 0, sx, cx], Ry = [cy, 0, sy, 0, 1, 0, -sy, 0, cy], Rz = [cz, -sz, 0, sz, cz, 0, 0, 0, 1];
  const R = mul3(mul3(Rz, Ry), Rx);
  const m = new Float64Array(16);
  for (let i = 0; i < 3; i++) {
    for (let j = 0; j < 3; j++) m[i * 4 + j] = R[i * 3 + j] * s[j];
    m[i * 4 + 3] = t[i];
  }
  m[15] = 1;
  return m;
}

// 2D homogeneous texture matrix (noclip's calcTexMtx)
function texMtx(ts, tt, ss, st, rot, cs, ct) {
  const th = rad(-rot), c = Math.cos(th), s = Math.sin(th);
  const D = [1, 0, ss * 0.5 * cs, 0, 1, st * (0.5 * ct - 1), 0, 0, 1];
  const R = [c, -s, 0, s, c, 0, 0, 0, 1];
  const Tr = [1, 0, -ss * 0.5 * cs, 0, 1, -st * (0.5 * ct - 1), 0, 0, 1];
  const S = [ss, 0, 0, 0, st, 0, 0, 0, 1];
  const m = mul3(mul3(mul3(S, Tr), R), D);
  m[2] += ts;
  m[5] += -tt;
  return m;
}

export class World {
  constructor(data) {
    this.d = data;
    this.dv = new DataView(data.buffer, data.byteOffset, data.byteLength);
    this.base = 0x20;
    const mainSize = this.u32(4), fixCount = this.u32(8), chunkCount = this.u32(12);
    if (chunkCount !== 8) throw new Error(`unexpected chunk count ${chunkCount}`);
    const tbl = this.base + mainSize + fixCount * 4, strs = tbl + chunkCount * 8;
    this.chunks = {};
    for (let i = 0; i < chunkCount; i++)
      this.chunks[this.str(strs + this.u32(tbl + i * 8 + 4))] = this.base + this.u32(tbl + i * 8);
    this._textures();
    this._vcd();
    this._materials();
    const info = this.chunks.information;
    this.version = this.s(this.u32(info));
    this.sNode = this.s(this.u32(info + 8));
    this.aNode = this.s(this.u32(info + 12));
    this.root = this._node(this.base + this.u32(info + 4), null);
  }

  u32(o) { return this.dv.getUint32(o); }
  f32(o, n = 1) {
    if (n === 1) return this.dv.getFloat32(o);
    return Array.from({length: n}, (_, i) => this.dv.getFloat32(o + 4 * i));
  }
  str(o) { let e = o; while (this.d[e]) e++; return String.fromCharCode(...this.d.subarray(o, e)); }
  s(rel) { return this.str(this.base + rel); }

  _textures() {
    const o = this.chunks.texture_table, n = this.u32(o);
    this.textureNames = Array.from({length: n}, (_, i) => this.s(this.u32(o + 4 + 4 * i)));
    this.textureIndex = Object.fromEntries(this.textureNames.map((n, i) => [n, i]));
  }

  _vcd() {
    const o = this.chunks.vcd_table, u = x => this.u32(o + x);
    this.posShift = u(0x44);
    const texShift = [u(0x48), u(0x4C), u(0x50)];
    const arr = (rel, comps, signed16, shift) => {
      if (!rel) return null;
      const a = this.base + rel, n = this.u32(a);
      if (!signed16) return this.d.slice(a + 4, a + 4 + n * comps);
      const out = new Float32Array(n * comps), k = 1 / (1 << shift);
      for (let i = 0; i < n * comps; i++) out[i] = this.dv.getInt16(a + 4 + 2 * i) * k;
      return out;
    };
    this.pos = arr(u(0x00), 3, true, this.posShift);
    this.clr = arr(u(0x0C), 4, false);
    this.tex = [0, 1, 2].map(i => arr(u(0x18 + 4 * i), 2, true, texShift[i]));
  }

  _materials() {
    const o = this.chunks.material_name_table, d = this.d;
    this.materials = new Map();
    for (let i = 0, n = this.u32(o); i < n; i++) {
      const name = this.s(this.u32(o + 4 + 8 * i)), mo = this.base + this.u32(o + 8 + 8 * i);
      let layer = d[mo + 0x0A];
      const ns = d[mo + 0x0B], samplers = new Array(ns);
      for (let j = 0; j < ns; j++) {
        const so = this.base + this.u32(mo + 0x0C + 4 * j), to = this.base + this.u32(so);
        layer = Math.max(layer, d[so + 0x0A]);
        const xf = mo + 0x2C + 0x1C * j;
        samplers[ns - j - 1] = {  // the game sets samplers up backwards
          texture: this.textureIndex[this.s(this.u32(to))] ?? -1,
          wrap_s: d[so + 8], wrap_t: d[so + 9], mtx: texMtx(...this.f32(xf, 7)),
        };
      }
      const tev = this.u32(mo + 0x110);
      this.materials.set(mo, {name, color: Array.from(d.subarray(mo + 4, mo + 8)), color_src: d[mo + 8],
                              layer: Math.min(layer, BLEND), samplers, tev_mode: tev ? d[this.base + tev] : 0});
    }
  }

  _node(o, parentMtx) {
    const d = this.d;
    const local = srt(this.f32(o + 0x18, 3), this.f32(o + 0x24, 3), this.f32(o + 0x30, 3));
    const dm = this.base + this.u32(o + 0x58);
    const node = {name: this.s(this.u32(o)), type: this.s(this.u32(o + 4)), local, anim: null,
                  mtx: parentMtx ? mul4(parentMtx, local) : local, cull: d[dm + 1], draw_flags: d[dm + 2],
                  hit_attr: this.u32(dm + 8), parts: [], children: []};
    for (let i = 0, n = this.u32(o + 0x5C); i < n; i++) {
      const matRel = this.u32(o + 0x60 + 8 * i), meshRel = this.u32(o + 0x64 + 8 * i);
      if (matRel) node.parts.push([this.materials.get(this.base + matRel), this.base + meshRel]);
    }
    for (let c = this.u32(o + 0x0C); c; c = this.u32(this.base + c + 0x10))
      node.children.push(this._node(this.base + c, node.mtx));
    return node;
  }

  // {animation name: {mesh name: [offsets, first key, last key]}}, mesh tracks only
  animations() {
    const o = this.chunks.animation_table, out = {};
    for (let i = 0, n = this.u32(o); i < n; i++) {
      const a = this.base + this.u32(o + 4 + 4 * i), tracks = {}, mt = this.u32(a + 0x0C);
      if (mt) {
        const t0 = this.base + mt;
        for (let j = 0, m = this.u32(t0); j < m; j++) {
          const e = this.base + this.u32(t0 + 4 + 4 * j), nk = this.u32(e + 0x58);
          if (!nk) continue;
          const key = k => { const f = e + 0x5C + k * (4 + 21 * 0x14) + 4;
                             return Array.from({length: 9}, (_, c) => this.f32(f + c * 0x14)); };
          tracks[this.s(this.u32(e))] = [this.f32(e + 4, 9), key(0), key(nk - 1)];
        }
      }
      out[this.s(this.u32(a))] = tracks;
    }
    return out;
  }

  // Animated nodes at the first or last key of the animations a script plays ({name: true for the last key})
  pose(anims, played) {
    for (const [name, last] of Object.entries(played))
      for (const [mesh, [offs, first, lastKey]] of Object.entries(anims[name] || {})) {
        const node = this.find(mesh);
        if (!node) continue;
        const k = last ? lastKey : first;
        node.anim = srt([0, 1, 2].map(c => offs[6 + c] ? k[6 + c] / offs[6 + c] : k[6 + c]),
                        [0, 1, 2].map(c => k[3 + c] - offs[3 + c]), [0, 1, 2].map(c => k[c] - offs[c]));
      }
    this._update(this.root, IDENTITY);
  }
  _update(node, parent) {
    node.mtx = mul4(parent, node.local);
    if (node.anim) node.mtx = mul4(node.mtx, node.anim);
    for (const c of node.children) this._update(c, node.mtx);
  }

  find(name, node = this.root) {
    if (node.name === name) return node;
    for (const c of node.children) { const r = this.find(name, c); if (r) return r; }
    return null;
  }
  *walk(node = this.root, skip = new Set()) {
    if (!node || skip.has(node.name)) return;
    yield node;
    for (const c of node.children) yield* this.walk(c, skip);
  }

  // One mesh as triangle soup: {pos: Float32Array(n*3), clr: Uint8Array(n*4) | null, uv: [Float32Array(n*2) | null x3]}
  mesh(meshOff) {
    const d = this.d;
    if (!d[meshOff + 3]) throw new Error('unpacked meshes are TTYD-only');
    const count = this.u32(meshOff + 4), bits = this.u32(meshOff + 8);
    const attrs = ['pos'];
    if (bits & 2) attrs.push('nrm');
    if (bits & 4) attrs.push('clr');
    if (bits & 8) attrs.push('clr1');
    for (let k = 0; k < 3; k++) if (bits & (16 << k)) attrs.push(`tex${k}`);
    if (bits & ~0x7F) throw new Error(`unexpected vcd bits 0x${bits.toString(16)}`);
    const na = attrs.length, idx = [];  // flat: na indices per vertex
    for (let j = 0; j < count; j++) {
      let p = this.base + this.u32(meshOff + 0x10 + 8 * j);
      const end = p + this.u32(meshOff + 0x14 + 8 * j);
      while (p < end) {
        const cmd = d[p];
        if (cmd === 0) { p++; continue; }
        const prim = cmd & 0xF8;
        if (![0x80, 0x90, 0x98, 0xA0].includes(prim)) throw new Error(`display list command 0x${cmd.toString(16)}`);
        const n = this.dv.getUint16(p + 1), v0 = p + 3;
        const vert = i => { for (let a = 0; a < na; a++) idx.push(this.dv.getUint16(v0 + (i * na + a) * 2)); };
        if (prim === 0x90) for (let i = 0; i < n - n % 3; i += 3) { vert(i); vert(i + 1); vert(i + 2); }
        else if (prim === 0x98) for (let i = 0; i < n - 2; i++) {
          if (i & 1) { vert(i + 1); vert(i); vert(i + 2); } else { vert(i); vert(i + 1); vert(i + 2); }
        }
        else if (prim === 0xA0) for (let i = 1; i < n - 1; i++) { vert(0); vert(i); vert(i + 1); }
        else {
          for (let q = 0; q + 3 < n; q += 4) { vert(q); vert(q + 1); vert(q + 2); }
          for (let q = 0; q + 3 < n; q += 4) { vert(q); vert(q + 2); vert(q + 3); }
        }
        p = v0 + n * na * 2;
      }
    }
    const nv = idx.length / na;
    if (!nv) return null;
    const col = Object.fromEntries(attrs.map((a, i) => [a, i]));
    const pos = new Float32Array(nv * 3);
    for (let v = 0; v < nv; v++) for (let c = 0; c < 3; c++) pos[v * 3 + c] = this.pos[idx[v * na] * 3 + c];
    let clr = null;
    if ('clr' in col) {
      clr = new Uint8Array(nv * 4);
      for (let v = 0; v < nv; v++) for (let c = 0; c < 4; c++) clr[v * 4 + c] = this.clr[idx[v * na + col.clr] * 4 + c];
    }
    const uv = [0, 1, 2].map(k => {
      if (!(`tex${k}` in col)) return null;
      const u = new Float32Array(nv * 2), a = col[`tex${k}`];
      for (let v = 0; v < nv; v++) { u[v * 2] = this.tex[k][idx[v * na + a] * 2]; u[v * 2 + 1] = this.tex[k][idx[v * na + a] * 2 + 1]; }
      return u;
    });
    return {pos, clr, uv};
  }

  // [node, material, mesh] in world space for every drawable part under a node (default: the S node)
  *meshes(rootName = null, skip = new Set()) {
    const top = this.find(rootName || this.sNode);
    if (!top) return;
    for (const node of this.walk(top, skip))
      for (const [mat, meshOff] of node.parts) {
        const m = this.mesh(meshOff);
        if (!m) continue;
        const t = node.mtx, p = m.pos, f = this.turned ? -1 : 1;  // turned: (x, z) -> (-x, -z) (render_blender TURNED)
        for (let i = 0; i < p.length; i += 3) {
          const x = p[i], y = p[i + 1], z = p[i + 2];
          p[i] = f * (t[0] * x + t[1] * y + t[2] * z + t[3]);
          p[i + 1] = t[4] * x + t[5] * y + t[6] * z + t[7];
          p[i + 2] = f * (t[8] * x + t[9] * y + t[10] * z + t[11]);
        }
        mat.samplers.forEach((smp, k) => {
          const uv = k < 3 && m.uv[k];
          if (!uv) return;
          const s = smp.mtx;
          for (let i = 0; i < uv.length; i += 2) {
            const u = uv[i], v = uv[i + 1];
            uv[i] = s[0] * u + s[1] * v + s[2];
            uv[i + 1] = s[3] * u + s[4] * v + s[5];
          }
        });
        yield [node, mat, m];
      }
  }
}
