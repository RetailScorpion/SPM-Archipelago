// Parser for SPM "AnimGroup" models (files/a/<name>, textures in a/<name>-): the blocks, chests, springs...
// a room's scripts spawn, and characters. A port of animgroup.py (after noclip.website's AnimGroup.ts).
// Still poses only: the rest pose, optionally with an animation's first keyframe (part visibility, texture frames).

export const WRAP_CLAMP = 0, WRAP_REPEAT = 1, WRAP_MIRROR = 2;

const str = (d, off, n) => { let e = off; while (e < off + n && d[e]) e++; return String.fromCharCode(...d.subarray(off, e)); };

function mul(a, b) {
  const o = new Float64Array(16);
  for (let r = 0; r < 4; r++) for (let c = 0; c < 4; c++) {
    let s = 0;
    for (let k = 0; k < 4; k++) s += a[r * 4 + k] * b[k * 4 + c];
    o[r * 4 + c] = s;
  }
  return o;
}
const T = (x, y, z) => Float64Array.of(1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z, 0, 0, 0, 1);
const S = (x, y, z) => Float64Array.of(x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1);
const RX = a => { const c = Math.cos(a), s = Math.sin(a); return Float64Array.of(1, 0, 0, 0, 0, c, -s, 0, 0, s, c, 0, 0, 0, 0, 1); };
const RY = a => { const c = Math.cos(a), s = Math.sin(a); return Float64Array.of(c, 0, s, 0, 0, 1, 0, 0, -s, 0, c, 0, 0, 0, 0, 1); };
const RZ = a => { const c = Math.cos(a), s = Math.sin(a); return Float64Array.of(c, -s, 0, 0, s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1); };
const rad = a => a * Math.PI / 180;

export class AnimGroup {
  constructor(data) {
    this.d = data;
    const dv = this.dv = new DataView(data.buffer, data.byteOffset, data.byteLength);
    const u = o => dv.getUint32(o);
    this.name = str(data, 0x04, 0x40);
    this.texName = str(data, 0x44, 0x40);
    const texmtxN = u(0x12C), texbaseN = u(0x130), texN = u(0x134), visN = u(0x13C), nodeN = u(0x140), groupN = u(0x144);
    this.shapeOff = u(0x14C); this.dcOff = u(0x150);
    this.posOff = u(0x154); this.idxPos = u(0x158);
    this.clrOff = u(0x164); this.idxClr = u(0x168);
    this.idxTex = Array.from({length: 8}, (_, i) => u(0x16C + 4 * i));
    this.texOff = u(0x18C);
    const texmtxOff = u(0x190), texbaseOff = u(0x194), texturesOff = u(0x198);
    this.drawOff = u(0x19C);
    const visOff = u(0x1A0), nodeOff = u(0x1A4), groupOff = u(0x1A8);
    // (idx add, trans s, trans t, scale s, scale t, rotate)
    this.texmtx = Array.from({length: texmtxN}, (_, i) => {
      const o = texmtxOff + 0x18 * i;
      return [data[o], dv.getFloat32(o + 4), dv.getFloat32(o + 8), dv.getFloat32(o + 12), dv.getFloat32(o + 16), dv.getFloat32(o + 20)];
    });
    this.texbase = Array.from({length: texbaseN}, (_, i) => [u(texbaseOff + 8 * i), dv.getInt32(texbaseOff + 8 * i + 4)]);
    this.textures = Array.from({length: texN}, (_, i) => u(texturesOff + 0x40 * i + 4));
    this.vis = data.slice(visOff, visOff + visN);
    this.node = Array.from({length: nodeN}, (_, i) => dv.getFloat32(nodeOff + 4 * i));
    this.anims = {};
    const animN = u(0x148), animOff = u(0x1AC);
    for (let i = 0; i < animN; i++) { const a = animOff + 0x40 * i; this.anims[str(data, a, 0x3C)] = u(a + 0x3C); }
    this.groups = Array.from({length: groupN}, (_, i) => {
      const g = groupOff + 0x58 * i;
      return {name: str(data, g, 0x40), next: dv.getInt32(g + 0x40), child: dv.getInt32(g + 0x44), shape: dv.getInt32(g + 0x48),
              vis: u(g + 0x4C), node: u(g + 0x50), ssc: !!u(g + 0x54)};
    });
    this.hidden = new Set();  // group names left out with everything under them
  }

  // An animation's first keyframe: which parts show and which texture frame
  pose(anim) {
    const off = this.anims[anim];
    if (!off) return false;
    const d = this.d, dv = this.dv, u = o => dv.getUint32(o);
    const frame = off + u(off + 0x28), tmUpd = off + u(off + 0x34), visUpd = off + u(off + 0x38);
    const tmStart = u(frame + 0x14), tmN = u(frame + 0x18), visStart = u(frame + 0x1C), visN = u(frame + 0x20);
    let idx = 0;
    for (let k = 0; k < tmN; k++) {
      const e = tmUpd + (tmStart + k) * 0x0C;
      idx += d[e];
      if (idx < this.texmtx.length) {
        this.texmtx[idx][0] += dv.getInt8(e + 1);
        this.texmtx[idx][1] += dv.getFloat32(e + 4);
        this.texmtx[idx][2] += dv.getFloat32(e + 8);
      }
    }
    idx = 0;
    for (let k = 0; k < visN; k++) {
      const e = visUpd + (visStart + k) * 2;
      idx += d[e];
      const v = dv.getInt8(e + 1);
      if (v && idx < this.vis.length) this.vis[idx] = v === 1 ? 1 : 0;
    }
    return true;
  }

  _nodeMatrix(i, sscParent) {
    const n = this.node.slice(i, i + 24);
    const t = n.slice(0, 3), sc = n.slice(3, 6), r1 = n.slice(6, 9), r2 = n.slice(9, 12);
    const rc = n.slice(12, 15), scc = n.slice(15, 18), rp = n.slice(18, 21), sp = n.slice(21, 24);
    const scale = mul(mul(T(scc[0] + sp[0], scc[1] + sp[1], scc[2] + sp[2]), S(...sc)), T(-scc[0], -scc[1], -scc[2]));
    let rot = [RZ(rad(r2[2])), RY(rad(r2[1])), RX(rad(r2[0])), RZ(rad(r1[2] * 2)), RY(rad(r1[1] * 2)), RX(rad(r1[0] * 2))].reduce(mul);
    rot = mul(mul(T(rc[0] + rp[0], rc[1] + rp[1], rc[2] + rp[2]), rot), T(-rc[0], -rc[1], -rc[2]));
    if (sscParent >= 0) {
      const p = this.node.slice(sscParent + 3, sscParent + 6);
      rot = mul(S(1 / p[0], 1 / p[1], 1 / p[2]), rot);
    }
    return mul(mul(T(...t), rot), scale);
  }

  *_walk(gi, parentGi, parentMtx) {
    while (gi !== -1) {
      const g = this.groups[gi];
      if (!this.hidden.has(g.name) && (g.vis >= this.vis.length || this.vis[g.vis])) {
        const ssc = g.ssc && parentGi >= 0 ? this.groups[parentGi].node : -1;
        const m = mul(parentMtx, this._nodeMatrix(g.node, ssc));
        if (g.shape !== -1) yield [g.shape, m];
        if (g.child !== -1) yield* this._walk(g.child, gi, m);
      }
      gi = g.next;
    }
  }

  _shape(si) {
    const d = this.d, dv = this.dv, u = o => dv.getUint32(o);
    const s = this.shapeOff + 0xA8 * si, name = str(d, s, 0x40);
    const posFirst = u(s + 0x40), clrFirst = u(s + 0x50), texFirst = u(s + 0x58);
    const drawStart = u(s + 0x98), drawCnt = u(s + 0x9C), cull = u(s + 0xA4);
    const out = [];
    for (let k = 0; k < drawCnt; k++) {
      const dr = this.drawOff + (drawStart + k) * 0x6C, texCount = u(dr);
      const texId = texCount ? dv.getInt32(dr + 0x10) : -1;
      const runStart = u(dr + 0x38), runCnt = u(dr + 0x3C), ip = u(dr + 0x40), ic = u(dr + 0x48), it = u(dr + 0x4C);
      const pos = [], clr = [], uv = [];
      for (let j = 0; j < runCnt; j++) {
        const e = this.dcOff + (runStart + j) * 8, start = u(e), n = u(e + 4);
        if (n < 3) continue;
        for (let t = 1; t < n - 1; t++) for (const v of [0, t, t + 1]) {  // a fan
          const gp = u(this.idxPos + (start + ip + v) * 4), po = this.posOff + (posFirst + gp) * 12;
          pos.push(dv.getFloat32(po), dv.getFloat32(po + 4), dv.getFloat32(po + 8));
          const gc = u(this.idxClr + (start + ic + v) * 4), co = this.clrOff + (clrFirst + gc) * 4;
          clr.push(d[co], d[co + 1], d[co + 2], d[co + 3]);
          if (texCount) {
            const gt = u(this.idxTex[0] + (start + it + v) * 4), to = this.texOff + (texFirst + gt) * 8;
            uv.push(dv.getFloat32(to), dv.getFloat32(to + 4));
          }
        }
      }
      if (pos.length) out.push([name, texId, cull, {pos: Float32Array.from(pos), clr: Uint8Array.from(clr),
                                                     uv: [uv.length ? Float32Array.from(uv) : null, null, null]}]);
    }
    return out;
  }

  // [TPL texture index, wrap_s, wrap_t, [trans s, trans t, scale s, scale t]] for a draw's tex id
  textureFor(texId) {
    const [add, ts, tt, ss, st] = texId < this.texmtx.length ? this.texmtx[texId] : [0, 0, 0, 1, 1, 0];
    const [base, flags] = this.texbase[texId];
    const ws = flags & 4 ? WRAP_MIRROR : flags & 1 ? WRAP_REPEAT : WRAP_CLAMP;
    const wt = flags & 8 ? WRAP_MIRROR : flags & 2 ? WRAP_REPEAT : WRAP_CLAMP;
    return [this.textures[base + add], ws, wt, [ts, tt, ss, st]];
  }

  // [shape name, TPL texture index or -1, wrap_s, wrap_t, cull, mesh] for the rest pose, in model space
  *meshes() {
    const I = Float64Array.of(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1);
    for (const [si, m] of this._walk(this.groups.length - 1, -1, I))
      for (const [name, texId, cull, mesh] of this._shape(si)) {
        const p = mesh.pos;
        for (let i = 0; i < p.length; i += 3) {
          const x = p[i], y = p[i + 1], z = p[i + 2];
          p[i] = m[0] * x + m[1] * y + m[2] * z + m[3];
          p[i + 1] = m[4] * x + m[5] * y + m[6] * z + m[7];
          p[i + 2] = m[8] * x + m[9] * y + m[10] * z + m[11];
        }
        let tex = -1, ws = WRAP_REPEAT, wt = WRAP_REPEAT;
        if (texId >= 0 && mesh.uv[0]) {
          let x;
          [tex, ws, wt, x] = this.textureFor(texId);
          const [ts, tt, ss, st] = x, uv = mesh.uv[0];
          for (let i = 0; i < uv.length; i += 2) { uv[i] = uv[i] * ss + ts; uv[i + 1] = uv[i + 1] * st + tt; }
        }
        yield [name, tex, ws, wt, cull, mesh];
      }
  }
}
