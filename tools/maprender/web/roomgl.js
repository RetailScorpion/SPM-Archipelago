// Draws a room with WebGL2 as render_blender.py does with Blender: the same parts left out, the same objects
// (blocks, chests, springs...), pipe caps and locks, the same camera (tilted by pitch, turned by yaw,
// orthographic) and frame (crop rules, stage images in their room's frame), the same material maths (texture x
// vertex or material colour, in linear light, written out as sRGB), and the same room info (doors, objects,
// locks with their pixel positions). compose.js adds the backgrounds.
//
//   const disc = new Disc('/disc/');                    // the extracted game's files/ folder, over HTTP
//   const built = await buildRoom('he1_01', disc, job, scripts, frames);
//   const canvas = drawGroups(built, built.groups);     // the model; drawGroups(built, built.lockGroups): locks
//
// job: web/job.json (make_job.py); scripts: build/maps/scripts.json; frames: {room: info} of rooms built
// before, so a stage image takes its room's frame. Not ported: ceiling cutting (off in every room) and THICKEN
// (empty).

import {World, OPAQUE, ALPHA_TEST, BLEND} from './mapdat.js';
import {AnimGroup} from './animgroup.js';
import {roomFiles, decodeTpl} from './spmread.js';

const FAR_BEHIND = 150;  // model units
const PIT_DEPTH = 3, DOOR_HEIGHT = 7, SMALL_PIECE = 0.05;
const CHAPTER_DOOR_ROOMS = new Set(['he1_01', 'mi1_01', 'ta1_01', 'sp1_01', 'gn1_01', 'an1_01']);
// render_blender.py's tables (see there for why each is)
const FORCE_SHOW = {
  he3_04: ['doa'], mac_01: ['iwa_01', 'before_iwa'], mac_11: ['iwa_01'],
  he1_01: ['sc_doa_01'], mi1_01: ['sc_doa_02'], ta1_01: ['sc_doa_03'], sp1_01: ['sc_doa_04'],
  gn1_01: ['sc_doa_05'], an1_01: ['sc_doa_07'], ls1_01: ['doa_01'],
  mac_12: ['A_doa_06', 'dokan_06', 'ereve_03', 'ereve_04'],
  mac_02: [6, 8, 9, 10, 11, 12, 13].map(n => `A_doa_${String(n).padStart(2, '0')}`).concat(['dokan_03', 'ereve_03', 'ereve_04']),
};
const FORCE_HIDE = {
  mac_02: ['yane'], mac_12: ['yane', 'u_yane'], mac_09: ['o_yane'], mac_19: ['u_yane'], mac_06: ['yane'],
  mac_16: ['yane'], mac_05: ['group6'], mac_15: ['group6'], an1_06: ['C_ryou'],
};
const CAP_HEIGHT = {ta1_03: {polySurface51: 25.4}};
const DRAW_ARROWS = {ls3_10: ['pCube8_q00036', Array.from({length: 8}, (_, i) => `pCube8_q000${37 + i}`)]};
const TURNED = new Set(['mac_19']);
const TOP_AT = {ta3_04: 27.4};
const CAP_TEXTURE = ['mac_02', 'kowarenai_block'];

const BLOCK_MODELS = {6: 'MOBJ_damar_block', 0: 'MOBJ_r_block', 1: 'MOBJ_hatena_block', 2: 'MOBJ_r_hatena_block',
  3: 'MOBJ_10Count_block', 4: 'MOBJ_su_block', 7: 'MOBJ_r_block_red', 8: 'MOBJ_pera_r_block', 9: 'MOBJ_r_block',
  10: 'MOBJ_pera_hatena_block', 11: 'MOBJ_hatena_block', 12: 'MOBJ_p_b_sui_block', 13: 'MOBJ_p_b_sui_block',
  14: 'MOBJ_p_r_sui_block', 15: 'MOBJ_p_r_sui_block', 16: 'MOBJ_Roll_block', 17: 'MOBJ_Roll_block',
  18: 'MOBJ_RedSwitchBlock01', 19: 'MOBJ_RedSwitchBlock02', 20: 'MOBJ_RedSwitchBlock03', 21: 'MOBJ_RedSwitchBlock04',
  5: 'MOBJ_mame_renga', 22: 'MOBJ_nage_block', 24: 'MOBJ_p_r_sui_block', 25: 'MOBJ_p_b_sui_block',
  26: 'MOBJ_zyu_sui_a', 27: 'MOBJ_zyu_sui_b'};
const BLOCKS_3D_ONLY = new Set([9, 11, 13, 15, 17]);
const SPRING_MODELS = {0: 'MOBJ_BlueJumpStand', 1: 'MOBJ_RedJumpStand'};
const CLOUD_MODELS = {0: 'MOBJ_jump_kumo', 1: 'MOBJ_big_jump_kumo'};
const CHEST_MODELS = {0: 'MOBJ_thako', 1: 'MOBJ_big_thako', 2: 'MOBJ_thako', 3: 'MOBJ_big_thako'};
const HAMMER_MODELS = {0: 'MOBJ_hunmer_block_lv1', 1: 'MOBJ_hunmer_block_lv1', 2: 'MOBJ_hunmer_block_lv2', 3: 'MOBJ_hunmer_block_kakushi_mac'};
const IDLE_ANIMS = ['S_1', 'S_N', 'stand', 'S_close', 'close'];
const STAKE_UP = {0: 50, 1: 75}, STAKE_DOWN = 10;
const STAKES_DOWN = {ta2_01: new Set(['pile2', 'pile3', 'pile5'])};

const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const startsAny = (room, prefixes) => (prefixes || []).some(p => room.startsWith(p));

// The disc's files over HTTP, each fetched once (a missing one is null)
export class Disc {
  constructor(base) { this.base = base; this.cache = new Map(); this.rooms = new Map(); this.models = new Map(); }
  file(path) {
    if (!this.cache.has(path))
      this.cache.set(path, fetch(this.base + path).then(r => r.ok ? r.arrayBuffer().then(b => new Uint8Array(b)) : null));
    return this.cache.get(path);
  }
  room(room, file) {
    const key = `${room}/${file}`;
    if (!this.rooms.has(key)) this.rooms.set(key, roomFiles(this.base, room, file));
    return this.rooms.get(key);
  }
}

// ---- geometry helpers ----

function triNormals(p) {  // outward normals per triangle (GX front faces wind clockwise: negated cross product)
  const n = new Float64Array(p.length / 3);
  for (let t = 0, o = 0; t < p.length; t += 9, o += 3) {
    const e1 = [p[t + 3] - p[t], p[t + 4] - p[t + 1], p[t + 5] - p[t + 2]], e2 = [p[t + 6] - p[t], p[t + 7] - p[t + 1], p[t + 8] - p[t + 2]];
    let x = -(e1[1] * e2[2] - e1[2] * e2[1]), y = -(e1[2] * e2[0] - e1[0] * e2[2]), z = -(e1[0] * e2[1] - e1[1] * e2[0]);
    const l = Math.hypot(x, y, z) + 1e-12;
    n[o] = x / l; n[o + 1] = y / l; n[o + 2] = z / l;
  }
  return n;
}
function concat(arrays) {
  const out = new Float32Array(arrays.reduce((s, a) => s + a.length, 0));
  let o = 0;
  for (const a of arrays) { out.set(a, o); o += a.length; }
  return out;
}
function bbox(p) {
  const lo = [Infinity, Infinity, Infinity], hi = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i < p.length; i += 3) for (let k = 0; k < 3; k++) { lo[k] = Math.min(lo[k], p[i + k]); hi[k] = Math.max(hi[k], p[i + k]); }
  return [lo, hi];
}

function collisionParts(world, minFrac = 0) {
  const t = [...world.meshes(world.aNode)].map(([, , m]) => m.pos);
  if (!t.length || !minFrac) return t;
  const [lo, hi] = bbox(concat(t)), width = hi[0] - lo[0];
  return t.filter(p => { const [a, b] = bbox(p); return b[0] - a[0] >= minFrac * width; });
}
// upward collision faces: [heights, areas, all their points]
function floors(world, minFrac) {
  const t = collisionParts(world, minFrac);
  if (!t.length) return null;
  const p = concat(t), n = triNormals(p), h = [], area = [], pts = [];
  for (let i = 0, k = 0; i < p.length; i += 9, k++) {
    if (n[k * 3 + 1] <= 0.7) continue;
    h.push((p[i + 1] + p[i + 4] + p[i + 7]) / 3);
    const e1 = [p[i + 3] - p[i], p[i + 4] - p[i + 1], p[i + 5] - p[i + 2]], e2 = [p[i + 6] - p[i], p[i + 7] - p[i + 1], p[i + 8] - p[i + 2]];
    area.push(0.5 * Math.hypot(e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]));
    for (let v = 0; v < 9; v += 3) pts.push([p[i + v], p[i + v + 1], p[i + v + 2]]);
  }
  return h.length ? {h, area, pts} : null;
}
function weightedMedian(h, area) {
  const o = h.map((_, i) => i).sort((a, b) => h[a] - h[b]);
  const cw = [];
  let s = 0;
  for (const i of o) cw.push(s += area[i]);
  let k = cw.findIndex(c => c >= s / 2);  // numpy searchsorted (left)
  if (k < 0) k = o.length;
  return h[o[Math.min(o.length - 1, k)]];
}
function floorLevels(world, up, minFrac) {
  const f = floors(world, minFrac);
  if (!f) return [null, null];
  const main = weightedMedian(f.h, f.area);
  return [Math.min(...f.pts.map(q => dot(q, up))), Math.min(...f.h) < main - PIT_DEPTH];
}
export function mainFloor(world) {
  const f = floors(world, 0);
  return f ? weightedMedian(f.h, f.area) : null;
}
function collisionTop(world, up, minFrac) {
  const t = collisionParts(world, minFrac);
  if (!t.length) return null;
  let top = -Infinity;
  for (const p of t) for (let i = 0; i < p.length; i += 3) top = Math.max(top, p[i] * up[0] + p[i + 1] * up[1] + p[i + 2] * up[2]);
  return top;
}

function skipReason(mat, mesh) {
  if (mat.samplers.length) return null;
  if (mat.color_src === 1 && mesh.clr) {
    const c = mesh.clr;
    let max = 0, min = 255, alpha = 0;
    for (let i = 0; i < c.length; i += 4) {
      max = Math.max(max, c[i], c[i + 1], c[i + 2]);
      min = Math.min(min, c[i], c[i + 1], c[i + 2]);
      alpha += c[i + 3];
    }
    if (max < 12) return 'black mask';
    if (/^lambert1($|_)/.test(mat.name) && min > 250) return 'flat white, default material';
    if (mat.layer === BLEND && alpha / (c.length / 4) < 250) return 'untextured translucent';
  }
  return null;
}

function hasMask(world, parts) {
  const xr = ms => { let lo = Infinity, hi = -Infinity; for (const m of ms) for (let i = 0; i < m.pos.length; i += 3) { lo = Math.min(lo, m.pos[i]); hi = Math.max(hi, m.pos[i]); } return [lo, hi]; };
  const [lo, hi] = parts.length ? xr(parts.map(p => p[2])) : [0, 0];
  for (const node of world.walk(world.find(world.sNode))) {
    if (!node.name.toLowerCase().includes('msk')) continue;
    const ms = [...world.meshes(node.name)].map(p => p[2]);
    if (ms.length && hi - lo > 0) { const [a, b] = xr(ms); if (b - a >= 0.9 * (hi - lo)) return true; }
  }
  return false;
}

// ---- pipe caps ----

function box(x, y, z, w, h, d) {  // 36 vertices, GX clockwise winding
  const X = [x, x + w], Y = [y, y + h], Z = [z, z + d];
  const faces = [
    [[X[0], Y[0], Z[1]], [X[1], Y[0], Z[1]], [X[1], Y[1], Z[1]], [X[0], Y[1], Z[1]]],
    [[X[1], Y[0], Z[0]], [X[0], Y[0], Z[0]], [X[0], Y[1], Z[0]], [X[1], Y[1], Z[0]]],
    [[X[0], Y[0], Z[0]], [X[0], Y[0], Z[1]], [X[0], Y[1], Z[1]], [X[0], Y[1], Z[0]]],
    [[X[1], Y[0], Z[1]], [X[1], Y[0], Z[0]], [X[1], Y[1], Z[0]], [X[1], Y[1], Z[1]]],
    [[X[0], Y[1], Z[1]], [X[1], Y[1], Z[1]], [X[1], Y[1], Z[0]], [X[0], Y[1], Z[0]]],
    [[X[0], Y[0], Z[0]], [X[1], Y[0], Z[0]], [X[1], Y[0], Z[1]], [X[0], Y[0], Z[1]]],
  ];
  const out = [];
  for (const [a, b, c, e] of faces) for (const v of [a, c, b, a, e, c]) out.push(...v);
  return out;
}

async function pipeCaps(parts, script, pitchDeg, yawDeg, textures, pipeTex, disc, job) {
  const pipes = new Map(), other = [];
  for (const [node, mat, mesh] of parts) {
    const t = mat.samplers.length ? mat.samplers[0].texture : -1;
    if (pipeTex.has(t)) { if (!pipes.has(node)) pipes.set(node, []); pipes.get(node).push(mesh.pos); }
    else other.push(mesh.pos);
  }
  if (!pipes.size || !other.length) return [];
  const o3 = concat(other);
  const pitch = pitchDeg * Math.PI / 180, yaw = yawDeg * Math.PI / 180;
  const back = [-Math.cos(pitch) * Math.sin(yaw), Math.sin(pitch), Math.cos(pitch) * Math.cos(yaw)];
  const entrances = (script.doors || []).filter(d => d.kind === 'pipe');
  const found = [];
  for (const [node, ps] of pipes) {
    const p = concat(ps), n = triNormals(p);
    let top = -Infinity;
    for (let i = 1; i < p.length; i += 3) top = Math.max(top, p[i]);
    let walls = false;
    for (let t = 0, k = 0; t < p.length; t += 9, k++) {
      const ymax = Math.max(p[t + 1], p[t + 4], p[t + 7]);
      if (ymax > top - 0.3 && Math.abs(n[k * 3 + 1]) < 0.3) { walls = true; break; }
    }
    if (!walls) continue;
    const [lo, hi] = bbox(p);
    if (!(hi[0] - lo[0] >= 6.5 && hi[0] - lo[0] <= 8.5) || !(hi[2] - lo[2] >= 1 && hi[2] - lo[2] <= 6) || hi[1] - lo[1] < 6) continue;
    if (entrances.some(d => [d.hit2d, d.hit3d, d.mapobj].includes(node.name))) continue;
    const org = [(lo[0] + hi[0]) / 2, top + 0.3, (lo[2] + hi[2]) / 2];
    let blocked = false;
    for (let t = 0; t < o3.length && !blocked; t += 9) {  // Moller-Trumbore towards the camera
      const a = [o3[t], o3[t + 1], o3[t + 2]];
      const e1 = [o3[t + 3] - a[0], o3[t + 4] - a[1], o3[t + 5] - a[2]], e2 = [o3[t + 6] - a[0], o3[t + 7] - a[1], o3[t + 8] - a[2]];
      const h = [back[1] * e2[2] - back[2] * e2[1], back[2] * e2[0] - back[0] * e2[2], back[0] * e2[1] - back[1] * e2[0]];
      const det = dot(e1, h);
      if (Math.abs(det) <= 1e-9) continue;
      const f = 1 / det, sv = [org[0] - a[0], org[1] - a[1], org[2] - a[2]], u = f * dot(sv, h);
      const q = [sv[1] * e1[2] - sv[2] * e1[1], sv[2] * e1[0] - sv[0] * e1[2], sv[0] * e1[1] - sv[1] * e1[0]];
      const v = f * dot(q, back), tt = f * dot(e2, q);
      if (u >= 0 && v >= 0 && u + v <= 1 && tt > 0.05) blocked = true;
    }
    if (!blocked) found.push([lo, hi, top]);
  }
  if (!found.length) return [];
  if (!disc.capTexture) disc.capTexture = (async () => {
    const [room, name] = CAP_TEXTURE, f = await disc.room(room, job.map_files?.[room] || room);
    const w = new World(f[`map/${room}/map.dat`]);
    return decodeTpl(f[`map/${room}/texture.tpl`])[w.textureNames.indexOf(name)];
  })();
  const ti = textures.length;
  textures.push(await disc.capTexture);
  const mat = {name: 'pipe_cap', color: [255, 255, 255, 255], color_src: 0, layer: OPAQUE, tev_mode: 0,
               samplers: [{texture: ti, wrap_s: 1, wrap_t: 1}]};
  const pos = [], uv = [];
  for (const [lo, hi, top] of found) {
    const w = (hi[0] - lo[0]) / 2, d = Math.max(hi[2] - lo[2], 5) / 2, cz = (lo[2] + hi[2]) / 2;
    for (let i = 0; i < 2; i++) for (let k = 0; k < 2; k++) {
      pos.push(...box(lo[0] + i * w, top, cz - d + k * d, w, w, d));
      for (let f = 0; f < 6; f++) uv.push(0, 0, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1);
    }
  }
  return [[mat, {pos: Float32Array.from(pos), clr: null, uv: [Float32Array.from(uv), null, null]}, found.length]];
}

// ---- objects ----

async function mobjModel(disc, room, kind, typ) {
  let name = {block: BLOCK_MODELS[typ & 0xFF], chest: CHEST_MODELS[typ], save: 'MOBJ_save_block', star_block: 'MOBJ_eria_block',
              stake: 'MOBJ_hip_kui', spring: SPRING_MODELS[typ], cloud: CLOUD_MODELS[typ], hammer: HAMMER_MODELS[typ],
              lock: 'MOBJ_zyo'}[kind];
  if (name && room.startsWith('ta') && await disc.file(`a/${name}_STG3`)) name += '_STG3';
  return name && await disc.file(`a/${name}`) ? name : null;
}

// [TPL textures, [[material, cull, mesh]]] for a model in its idle pose, without the groups named in hide
export function parseModel(disc, name, hide = []) {
  const key = `${name}|${[...hide].sort().join(',')}`;
  if (!disc.models.has(key)) disc.models.set(key, (async () => {
    const ag = new AnimGroup(await disc.file(`a/${name}`));
    ag.hidden = new Set(hide);
    const bright = ag.groups.some(g => g.name === 'hatena_C');
    if (!bright) for (const a of IDLE_ANIMS) if (ag.pose(a)) break;
    let tplData = null;
    for (const n of [ag.texName, name]) if (n && (tplData = await disc.file(`a/${n}-`))) break;
    if (!tplData) return [[], []];
    const tpl = decodeTpl(tplData), parts = [...ag.meshes()], shapes = new Set(parts.map(p => p[0])), out = [];
    for (const [shape, tex, ws, wt, cull, mesh] of parts) {
      if (shape.startsWith('su_block') && shapes.size > 1 && !name.includes('MOBJ_su_block')) continue;
      if (bright && !shape.startsWith('hatena_C')) continue;
      const mat = {name: `${name}_${shape}_${tex}`, color: [255, 255, 255, 255], color_src: 1, layer: ALPHA_TEST, tev_mode: 0,
                   samplers: tex >= 0 ? [{texture: tex, wrap_s: ws, wrap_t: wt}] : []};
      out.push([mat, {0: 1, 1: 0}[cull] ?? 2, mesh]);
    }
    return [tpl, out];
  })());
  return disc.models.get(key);
}

function stakeHeight(room, m, pounded) {
  const r = room.slice(-3, -1) === '_s' ? room.split('_s')[0] : room;
  const down = pounded.has(m.name) || (STAKES_DOWN[r] && STAKES_DOWN[r].has(m.name));
  return (down ? STAKE_DOWN : STAKE_UP[m.type] ?? STAKE_UP[0]) / 10;
}

// The objects as draw groups, their textures added to the room's: [groups, placed, unplaced]
async function addMobjs(disc, room, mobjs, textures, pounded = new Set(), hidden = new Set()) {
  const placed = [], unplaced = [], groups = new Map(), bases = {};
  for (const m of mobjs) {
    if (hidden.has(m.name)) continue;
    const name = await mobjModel(disc, room, m.kind, m.type);
    if (!name) { unplaced.push(m); continue; }
    const [tpl, parts] = await parseModel(disc, name);
    if (!(name in bases)) { bases[name] = textures.length; textures.push(...tpl); }
    const fade = m.kind === 'block' && BLOCKS_3D_ONLY.has(m.type & 0xFF) ? 0.45 : 1;
    const off = m.pos.map(v => v / 10);
    const height = m.kind === 'stake' ? stakeHeight(room, m, pounded) : null;
    const rot = (m.rot || 0) * Math.PI / 180, c = Math.cos(rot), s = Math.sin(rot);
    for (const [mat, cull, mesh] of parts) {
      const key = `mobj:${mat.name}#${cull}#${fade}`;
      if (!groups.has(key))
        groups.set(key, {mat: {...mat, fade, samplers: mat.samplers.map(sm => ({...sm, texture: bases[name] + sm.texture}))}, cull, chunks: []});
      const src = mesh.pos, pos = new Float32Array(src.length);
      for (let i = 0; i < src.length; i += 3) {
        let x = src[i], y = src[i + 1], z = src[i + 2];
        if (height !== null) {
          if (mat.name.includes('_downShape_')) y *= height;
          else if (mat.name.includes('_hedShape_')) y += height - 1;
        }
        if (rot) [x, z] = [c * src[i] + s * src[i + 2], -s * src[i] + c * src[i + 2]];
        pos[i] = x + off[0]; pos[i + 1] = y + off[1]; pos[i + 2] = z + off[2];
      }
      groups.get(key).chunks.push({...mesh, pos});
    }
    placed.push({...m, model: name});
  }
  return [[...groups.values()], placed, unplaced];
}

// ---- info ----

export function project(info, p) {
  return [(dot(p, info.right) - info.x0) * info.ppu, (info.y0 - dot(p, info.up)) * info.ppu];
}
const r1 = v => Math.round(v * 10) / 10;

function locateDoors(world, script, info) {
  const out = [];
  for (const door of script.doors || []) {
    const d = {...door};
    if (d.pos && !['hit3d', 'hit2d', 'mapobj'].some(k => d[k])) {
      const px = project(info, d.pos.map(v => v / 10)), r = 2.5 * info.ppu;
      Object.assign(d, {located_by: 'position', world: d.pos.map(r1), px: px.map(r1),
                        box: [r1(px[0] - r), r1(px[1] - 2 * r), r1(px[0] + r), r1(px[1])]});
      out.push(d);
      continue;
    }
    for (const key of ['hit3d', 'hit2d', 'mapobj']) {
      const name = d[key];
      if (!name || name === info.room) continue;
      const pts = [...world.meshes(name)].map(([, , m]) => m.pos);
      if (!pts.length) continue;
      const [lo, hi] = bbox(concat(pts));
      if ((d.kind === 'map_door' || d.kind === 'door') && hi[1] - lo[1] > DOOR_HEIGHT) hi[1] = lo[1] + DOOR_HEIGHT;
      const corners = [];
      for (const x of [lo[0], hi[0]]) for (const y of [lo[1], hi[1]]) for (const z of [lo[2], hi[2]]) corners.push(project(info, [x, y, z]));
      const mid = [0, 1, 2].map(k => (lo[k] + hi[k]) / 2);
      Object.assign(d, {located_by: name, world: mid.map(v => r1(v * 10)), px: project(info, mid).map(r1),
                        box: [r1(Math.min(...corners.map(c => c[0]))), r1(Math.min(...corners.map(c => c[1]))),
                              r1(Math.max(...corners.map(c => c[0]))), r1(Math.max(...corners.map(c => c[1])))]});
      break;
    }
    out.push(d);
  }
  return out;
}

function arrowLines(world, info, linePart, headParts) {
  const segs = [], heads = [];
  for (const [, , m] of world.meshes(linePart)) {
    const p = m.pos, ntri = p.length / 9;
    for (let i = 0; i + 1 < ntri; i += 2) {
      const q = [];
      for (let v = 0; v < 6; v++) q.push([p[i * 9 + v * 3], p[i * 9 + v * 3 + 1], p[i * 9 + v * 3 + 2]]);
      let best = -1, a = 0, b = 0;
      for (let x = 0; x < 6; x++) for (let y = 0; y < 6; y++) {
        const dd = Math.hypot(q[x][0] - q[y][0], q[x][1] - q[y][1]);
        if (dd > best) { best = dd; a = x; b = y; }
      }
      if (best < 3) heads.push([0, 1, 2].map(k => q.reduce((s, v) => s + v[k], 0) / 6));
      else segs.push([q[a], q[b]]);
    }
  }
  for (const name of headParts) {
    const pts = [...world.meshes(name)].map(([, , m]) => m.pos);
    if (pts.length) { const c = concat(pts), n = c.length / 3; heads.push([0, 1, 2].map(k => { let s = 0; for (let i = k; i < c.length; i += 3) s += c[i]; return s / n; })); }
  }
  return segs.map(([a, b]) => {
    if (heads.length) {
      const near = p => Math.min(...heads.map(h => Math.hypot(p[0] - h[0], p[1] - h[1])));
      if (near(a) < near(b)) [a, b] = [b, a];
    }
    return [...project(info, a), ...project(info, b)].map(r1);
  });
}

// ---- the room ----

export async function buildRoom(room, disc, job, scripts, frames = {}) {
  const t0 = performance.now();
  const base = (job.variants || {})[room] || room;
  const files = await disc.room(base, (job.map_files || {})[base] || base);
  const world = new World(files[`map/${base}/map.dat`]);
  const turned = TURNED.has(base);
  world.turned = turned;
  const textures = decodeTpl(files[`map/${base}/texture.tpl`]);
  let script = scripts[base] || {};
  if (turned) script = {...script, mobjs: (script.mobjs || []).map(m => ({...m, pos: [-m.pos[0], m.pos[1], -m.pos[2]]}))};
  const stage = (job.force || {})[room] || {};
  const animEnd = new Set(stage.anim_end || []), animSkip = new Set(stage.anim_skip || []);
  const played = {};
  for (const [name, modes] of Object.entries(script.anims || {})) if (!animSkip.has(name)) played[name] = modes.includes('2');
  for (const name of animEnd) played[name] = true;
  world.pose(world.animations(), played);

  const show = new Set(stage.show || []), hide = new Set(stage.hide || []);
  const keep = new Set([...(FORCE_SHOW[base] || []), ...show].filter(n => !hide.has(n)));
  const leaveOut = new Set([...(FORCE_HIDE[base] || []), ...hide].filter(n => !show.has(n)));
  const hideTex = new Set(stage.hide_textures || []);
  const skip = new Set([...(script.hide || []).filter(n => !keep.has(n)), ...leaveOut]);
  const skipped = [];
  let parts = [];
  const texName = i => i >= 0 && i < world.textureNames.length ? world.textureNames[i] : null;
  for (const [node, mat, mesh0] of world.meshes(null, skip)) {
    let mesh = mesh0;
    let why = keep.has(node.name) ? null : skipReason(mat, mesh);
    const smp = mat.samplers[0];
    if (smp && (texName(smp.texture) || '').includes('bokasi')) why = 'blur effect';
    if (mat.samplers.some(sm => hideTex.has(texName(sm.texture)))) why = 'texture left out in this image';
    if (why === 'black mask' && startsAny(room, job.keep_outlines) && !node.name.toLowerCase().startsWith('msk')) why = null;
    if (why === 'flat white, default material' && /hashigo|hasigo/i.test(node.name)) why = null;
    if (why) { skipped.push(`${node.name} (${why})`); continue; }
    const cap = (CAP_HEIGHT[room] || {})[node.name];
    if (cap !== undefined) for (let i = 1; i < mesh.pos.length; i += 3) mesh.pos[i] = Math.min(mesh.pos[i], cap);
    parts.push([node, mat, mesh]);
  }
  for (const [part, delta] of Object.entries(stage.move || {})) {
    const under = new Set(world.find(part) ? world.walk(world.find(part)) : []);
    for (const [node, , mesh] of parts)
      if (under.has(node)) for (let i = 0; i < mesh.pos.length; i += 3) for (let k = 0; k < 3; k++) mesh.pos[i + k] += delta[k];
  }
  let floorZ = Infinity;
  for (const [, , m] of world.meshes(world.aNode)) { let lo = Infinity; for (let i = 2; i < m.pos.length; i += 3) lo = Math.min(lo, m.pos[i]); floorZ = Math.min(floorZ, lo); }
  if (floorZ < Infinity) {
    const back = floorZ - FAR_BEHIND;
    const far = new Set(parts.filter(([, , m]) => { let hi = -Infinity; for (let i = 2; i < m.pos.length; i += 3) hi = Math.max(hi, m.pos[i]); return hi < back; }));
    for (const [n] of far) skipped.push(`${n.name} (far background)`);
    parts = parts.filter(p => !far.has(p));
  }
  const bgTpls = Object.keys(files).filter(k => k.startsWith('bg/') && k.endsWith('.tpl')).sort();
  const decodedBg = Object.fromEntries(bgTpls.map(k => [k, decodeTpl(files[k])]));
  const hasBg = bgTpls.some(k => decodedBg[k].some(t => t.width > 16));
  const asDrawn = startsAny(room, job.as_drawn);
  const masked = hasBg && !asDrawn && hasMask(world, parts), indoor = !hasBg || masked;
  if (masked) {
    const under = new Set();
    for (const top of world.walk(world.find(world.sNode))) if (top.name.toLowerCase().includes('msk')) for (const n of world.walk(top)) under.add(n);
    for (const [n] of parts) if (under.has(n)) skipped.push(`${n.name} (mask)`);
    parts = parts.filter(([n]) => !under.has(n));
  }
  if (!asDrawn && ((job.cut_ceilings && indoor) || startsAny(room, job.cut_ceilings_in)))
    throw new Error('ceiling cutting is not ported (off in every room)');

  const groups = new Map();
  for (const [node, mat, mesh] of parts) {
    if (!mesh.pos.length) continue;
    const key = `${mat.name}#${node.cull}`;
    if (!groups.has(key)) groups.set(key, {mat, cull: node.cull, chunks: []});
    groups.get(key).chunks.push(mesh);
  }
  if (!groups.size) return {info: {room, error: 'no geometry'}};
  const pitchDeg = indoor ? (job.indoor_pitch ?? job.pitch) : job.pitch, yawDeg = job.yaw ?? 0;
  const pipeTex = new Set(world.textureNames.map((n, i) => n.toLowerCase().includes('dokan') ? i : -1).filter(i => i >= 0));
  const caps = await pipeCaps(parts, script, pitchDeg, yawDeg, textures, pipeTex, disc, job);
  for (const [mat, mesh] of caps) {
    const key = `${mat.name}#2`;
    if (!groups.has(key)) groups.set(key, {mat, cull: 2, chunks: []});
    groups.get(key).chunks.push(mesh);
  }
  for (const g of groups.values())
    if ((room === 'mac_02' || CHAPTER_DOOR_ROOMS.has(room.split('_s')[0])) && g.mat.name.includes('top_doa')) {
      g.mat = {...g.mat, invert_alpha: true};
      g.chunks = g.chunks.map(c => {
        if (!c.clr) return c;
        const clr = c.clr.slice();
        for (let i = 0; i < clr.length; i += 4) for (let k = 0; k < 3; k++) clr[i + k] = Math.min(255, clr[i + k] * 2);
        return {...c, clr};
      });
    }
  const roomGroups = [...groups.values()];
  const allpos = concat(roomGroups.flatMap(g => g.chunks.map(c => c.pos)));
  const [lo, hi] = bbox(allpos);

  // objects (locks get a picture of their own: drawn separately, the viewer shows them until opened)
  const allMobjs = script.mobjs || [];
  const locks = allMobjs.filter(m => m.kind === 'lock');
  const [mobjGroups, placed, unplaced] = await addMobjs(disc, room, allMobjs.filter(m => m.kind !== 'lock'), textures,
                                                        new Set(stage.stakes_down || []), new Set([...hide].filter(n => !show.has(n))));
  const [lockGroups] = locks.length ? await addMobjs(disc, room, locks.map(m => ({...m, rot: (m.rot || 0) + (turned ? 180 : 0)})), textures) : [[]];

  // frame
  const p = pitchDeg * Math.PI / 180, y = yawDeg * Math.PI / 180;
  const right = [Math.cos(y), 0, Math.sin(y)];
  const up = [Math.sin(p) * Math.sin(y), Math.cos(p), -Math.sin(p) * Math.cos(y)];
  const fwd = [Math.cos(p) * Math.sin(y), -Math.sin(p), -Math.cos(p) * Math.cos(y)];
  const corners = [];
  for (const cx of [lo[0], hi[0]]) for (const cy of [lo[1], hi[1]]) for (const cz of [lo[2], hi[2]]) corners.push([cx, cy, cz]);
  const sxs = corners.map(c => dot(c, right)), sys = corners.map(c => dot(c, up)), fs = corners.map(c => dot(c, fwd));
  let bottom = Math.min(...sys), top = Math.max(...sys), cropped = false;
  const both = startsAny(room, job.crop_above);
  let topCropped = both || startsAny(room, job.crop_top);
  if (base in TOP_AT) { top = Math.min(top, TOP_AT[base]); topCropped = true; }
  if (topCropped) { const ct = collisionTop(world, up, SMALL_PIECE); if (ct !== null) top = Math.min(top, ct + (job.top_margin ?? 6)); }
  if (both || startsAny(room, job.crop_below_floor)) {
    const [low, pit] = floorLevels(world, up, topCropped ? SMALL_PIECE : 0);
    if (low !== null) {
      if (pit) { bottom = Math.max(bottom, low); cropped = true; }
      else bottom = Math.max(bottom, low - (job.floor_margin ?? 12));
    }
  }
  const sxMin = Math.min(...sxs), sxMax = Math.max(...sxs), mx = (sxMax - sxMin) * 0.02, my = top - bottom;
  const left = sxMin - mx, rightX = sxMax + mx;
  const fBottom = bottom - (cropped ? 0 : my * 0.03), fTop = top + (topCropped ? 0 : my * (job.sky ?? 0.25));
  let width = rightX - left, height = fTop - fBottom;
  let ppu = job.ppu;
  if (width * ppu > job.max_px) ppu = job.max_px / width;
  if (height * ppu > job.max_px) ppu = job.max_px / height;
  let resX = Math.max(16, Math.ceil(width * ppu)), resY = Math.max(16, Math.ceil(height * ppu));
  let midX = (left + rightX) / 2, midY = (fBottom + fTop) / 2;
  const baseFrame = base !== room ? frames[base] : null;
  if (baseFrame && !baseFrame.error) {
    ppu = baseFrame.ppu; resX = baseFrame.width; resY = baseFrame.height;
    width = resX / ppu; height = resY / ppu;
    midX = baseFrame.x0 + width / 2; midY = baseFrame.y0 - height / 2;
  }
  const pixel = Math.max(width, height) / Math.max(resX, resY);  // Blender's ortho camera: the longer side
  const info = {room, width: resX, height: resY, ppu, pitch_deg: pitchDeg, yaw_deg: yawDeg,
                right: right.map(v => Math.round(v * 1e6) / 1e6), up: up.map(v => Math.round(v * 1e6) / 1e6),
                x0: midX - width / 2, y0: midY + height / 2, bounds: [lo, hi], triangles: allpos.length / 9,
                backgrounds: [], skipped_parts: skipped, ceiling_triangles_cut: 0, pipe_caps: caps.length ? caps[0][2] : 0,
                mobjs_not_drawn: unplaced, indoor, masked, hidden_by_script: script.hide || [], turned, main_floor: mainFloor(world)};
  const bgs = [];
  if (!masked) for (const k of bgTpls) for (const t of decodedBg[k]) bgs.push({texture: t, source: k});
  info.backgrounds = bgs.map((b, i) => ({file: `${room}_bg${i}.png`, source: b.source}));
  // positions use the rounded axes, as projection.py does from the json
  info.doors = locateDoors(world, script, info);
  if (DRAW_ARROWS[base]) info.arrows = arrowLines(world, info, ...DRAW_ARROWS[base]);
  info.mobjs = placed.map(m => ({...m, px: project(info, m.pos.map(v => v / 10)).map(r1)}));
  info.locks = locks.map(m => ({...m, px: project(info, m.pos.map(v => v / 10)).map(r1)}));
  info.seconds = Math.round((performance.now() - t0) / 100) / 10;
  const camera = {right, up, fwd, midX, midY, halfW: resX * pixel / 2, halfH: resY * pixel / 2,
                  near: Math.min(...fs) - 50, far: Math.max(...fs) + 50};
  return {info, camera, groups: [...roomGroups, ...mobjGroups], lockGroups, textures, backgrounds: bgs.map(b => b.texture)};
}

// ---- WebGL ----

const VS = `#version 300 es
in vec3 aPos; in vec4 aClr; in vec2 aUv;
uniform vec3 uRight, uUp, uFwd; uniform vec4 uFrame; uniform vec2 uDepth, uJitter;
out vec4 vClr; out vec2 vUv;
vec3 lin(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }
void main() {
  float x = (dot(aPos, uRight) - uFrame.x) / uFrame.z, y = (dot(aPos, uUp) - uFrame.y) / uFrame.w;
  float z = (dot(aPos, uFwd) - uDepth.x) / (uDepth.y - uDepth.x) * 2.0 - 1.0;
  gl_Position = vec4(x + uJitter.x, y + uJitter.y, z, 1.0);
  // vertex colours to linear light at each corner, then blended across the face (as Blender does: blending
  // the stored sRGB values first made shading gradients darker)
  vClr = vec4(lin(aClr.rgb), aClr.a); vUv = aUv;
}`;
const FS = `#version 300 es
precision highp float;
in vec4 vClr; in vec2 vUv;
uniform sampler2D uTex; uniform bool uHasTex, uVertexClr, uInvertAlpha; uniform vec4 uMatClr; uniform int uLayer; uniform float uFade;
out vec4 outClr;
vec3 lin(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }
void main() {
  vec4 ras = uVertexClr ? vClr : vec4(lin(uMatClr.rgb), uMatClr.a);
  vec3 col = ras.rgb; float a = ras.a;
  if (uHasTex) {
    vec4 t = texture(uTex, vUv);  // sRGB texture: comes back linear
    col *= t.rgb;
    a *= uInvertAlpha ? 1.0 - t.a : t.a;
  }
  float raw = a;
  if (uLayer == 0) a = 1.0;
  else if (uLayer == 1) a = a > 0.5 ? 1.0 : 0.0;
  if (uFade < 1.0) a = (uLayer == 0 ? raw : a) * uFade;  // see-through (blocks that only exist in 3D)
  if (a <= 0.0) discard;
  outClr = vec4(col * a, a);  // premultiplied, linear
}`;
const VS_QUAD = `#version 300 es
in vec2 aPos; out vec2 vUv;
void main() { vUv = aPos * 0.5 + 0.5; gl_Position = vec4(aPos, 0.0, 1.0); }`;
const FS_QUAD = `#version 300 es
precision highp float;
in vec2 vUv; uniform sampler2D uImg; uniform float uScale; uniform bool uFinal; out vec4 outClr;
vec3 srgb(vec3 c) { return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c)); }
void main() {
  vec4 c = texture(uImg, vUv) * uScale;  // (the canvas shows GL's bottom row at the bottom: no flip)
  if (!uFinal) { outClr = c; return; }  // a weighted sample, added to the sum
  c.a = c.a > 0.998 ? 1.0 : c.a;  // (rounding in the sum)
  outClr = c.a > 0.0 ? vec4(srgb(clamp(c.rgb / c.a, 0.0, 1.0)), c.a) : vec4(0.0);
}`;

function program(gl, vs, fs) {
  const p = gl.createProgram();
  for (const [type, src] of [[gl.VERTEX_SHADER, vs], [gl.FRAGMENT_SHADER, fs]]) {
    const s = gl.createShader(type);
    gl.shaderSource(s, src);
    gl.compileShader(s);
    if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(s));
    gl.attachShader(p, s);
  }
  gl.linkProgram(p);
  if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(p));
  return p;
}

// One WebGL context for every room (browsers allow only a few at a time); each picture is copied out
let shared = null;
function context() {
  if (shared) return shared;
  const canvas = document.createElement('canvas');
  const gl = canvas.getContext('webgl2', {premultipliedAlpha: false, preserveDrawingBuffer: true, antialias: false, alpha: true});
  if (!gl) throw new Error('no WebGL2');
  if (!gl.getExtension('EXT_color_buffer_float')) throw new Error('no float render targets');
  const prog = program(gl, VS, FS), quad = program(gl, VS_QUAD, FS_QUAD);
  const quadVao = gl.createVertexArray();
  gl.bindVertexArray(quadVao);
  const b = gl.createBuffer();
  gl.bindBuffer(gl.ARRAY_BUFFER, b);
  gl.bufferData(gl.ARRAY_BUFFER, Float32Array.of(-1, -1, 1, -1, -1, 1, 1, 1), gl.STATIC_DRAW);
  const l = gl.getAttribLocation(quad, 'aPos');
  gl.enableVertexAttribArray(l);
  gl.vertexAttribPointer(l, 2, gl.FLOAT, false, 0, 0);
  const WRAP = {0: gl.CLAMP_TO_EDGE, 1: gl.REPEAT, 2: gl.MIRRORED_REPEAT}, samplers = {true: {}, false: {}};
  for (const mip of [true, false]) for (const [w, mode] of Object.entries(WRAP)) {
    const s = gl.createSampler();
    gl.samplerParameteri(s, gl.TEXTURE_MIN_FILTER, mip ? gl.LINEAR_MIPMAP_LINEAR : gl.LINEAR);
    gl.samplerParameteri(s, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.samplerParameteri(s, gl.TEXTURE_WRAP_S, mode);  // Blender: one mode for both, wrap_s's
    gl.samplerParameteri(s, gl.TEXTURE_WRAP_T, mode);
    samplers[mip][w] = s;
  }
  shared = {canvas, gl, prog, quad, quadVao, samplers, maxSize: Math.min(gl.getParameter(gl.MAX_RENDERBUFFER_SIZE), gl.getParameter(gl.MAX_VIEWPORT_DIMS)[0])};
  return shared;
}

// Sub-pixel offsets and weights for the samples: Halton points within the filter radius, weighted by EEVEE's
// film filter (a Gaussian fitted to Blackman-Harris, sigma 0.284 of the radius; Blender's default radius 1.5 px)
function jitters(n, radius) {
  const halton = (i, b) => { let f = 1, r = 0; for (; i > 0; i = Math.floor(i / b)) { f /= b; r += f * (i % b); } return r; };
  const out = [];
  for (let i = 1; out.length < n && i < n * 20; i++) {
    const dx = (halton(i, 2) * 2 - 1) * radius, dy = (halton(i, 3) * 2 - 1) * radius, d2 = dx * dx + dy * dy;
    if (d2 > radius * radius) continue;
    out.push([dx, dy, Math.exp(-0.5 / (0.284 * 0.284) * d2 / (radius * radius))]);
  }
  return out;
}

function colorTarget(gl, W, H, made, withDepth, format = gl.RGBA16F) {
  const tex = gl.createTexture(), fb = gl.createFramebuffer();
  made.tex.push(tex); made.fb.push(fb);
  gl.bindTexture(gl.TEXTURE_2D, tex);
  gl.texStorage2D(gl.TEXTURE_2D, 1, format, W, H);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
  gl.bindFramebuffer(gl.FRAMEBUFFER, fb);
  gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
  if (withDepth) {
    const rb = gl.createRenderbuffer();
    made.rb.push(rb);
    gl.bindRenderbuffer(gl.RENDERBUFFER, rb);
    gl.renderbufferStorage(gl.RENDERBUFFER, gl.DEPTH_COMPONENT24, W, H);
    gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.RENDERBUFFER, rb);
  }
  return {tex, fb};
}

// Draws groups (built.groups: the room and its objects; built.lockGroups: the locks alone) onto a new canvas
// of the room's size: straight alpha, transparent background. Antialiased as EEVEE does: the scene drawn
// once per sample, shifted by a fraction of a pixel, the samples added up weighted by the film filter.
// (No mipmaps: Blender's renders match without them; with them, distant textures came out blurred and darker.)
export function drawGroups(built, groups, {samples = 32, radius = 1.5, mip = false} = {}) {
  const {info, camera, textures} = built;
  const {canvas, gl, prog, quad, quadVao, samplers: allSamplers, maxSize} = context();
  const samplers = allSamplers[mip];
  const W = info.width, H = info.height;
  if (W > maxSize || H > maxSize) throw new Error(`${W}x${H} is over this GPU's ${maxSize}`);
  canvas.width = W; canvas.height = H;
  const made = {fb: [], rb: [], tex: [], buf: [], vao: []};
  // the sum in 32-bit floats where the GPU can blend them (16-bit ones leave solid pixels a shade see-through)
  const sample = colorTarget(gl, W, H, made, true);
  const sum = colorTarget(gl, W, H, made, false, gl.getExtension('EXT_float_blend') ? gl.RGBA32F : gl.RGBA16F);

  gl.useProgram(prog);
  const U = n => gl.getUniformLocation(prog, n);
  gl.uniform3fv(U('uRight'), camera.right); gl.uniform3fv(U('uUp'), camera.up); gl.uniform3fv(U('uFwd'), camera.fwd);
  gl.uniform4f(U('uFrame'), camera.midX, camera.midY, camera.halfW, camera.halfH);
  gl.uniform2f(U('uDepth'), camera.near, camera.far);
  gl.uniform1i(U('uTex'), 0);

  const used = new Set(groups.map(g => g.mat.samplers[0]?.texture).filter(t => t !== undefined && t >= 0 && t < textures.length));
  const texs = {};
  for (const i of used) {
    const t = textures[i], tex = gl.createTexture();
    made.tex.push(tex);
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.SRGB8_ALPHA8, t.width, t.height, 0, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array(t.rgba.buffer, t.rgba.byteOffset, t.rgba.byteLength));
    gl.generateMipmap(gl.TEXTURE_2D);
    texs[i] = tex;
  }
  const loc = {pos: gl.getAttribLocation(prog, 'aPos'), clr: gl.getAttribLocation(prog, 'aClr'), uv: gl.getAttribLocation(prog, 'aUv')};
  const draws = groups.map(g => {
    const n = g.chunks.reduce((s, c) => s + c.pos.length / 3, 0);
    const pos = new Float32Array(n * 3), clr = new Uint8Array(n * 4).fill(255), uv = new Float32Array(n * 2);
    let o = 0;
    for (const c of g.chunks) {
      pos.set(c.pos, o * 3);
      if (c.clr) clr.set(c.clr, o * 4);
      if (c.uv[0]) uv.set(c.uv[0], o * 2);
      o += c.pos.length / 3;
    }
    const vao = gl.createVertexArray();
    made.vao.push(vao);
    gl.bindVertexArray(vao);
    for (const [l, data, size, type, norm] of [[loc.pos, pos, 3, gl.FLOAT, false], [loc.clr, clr, 4, gl.UNSIGNED_BYTE, true], [loc.uv, uv, 2, gl.FLOAT, false]]) {
      const b = gl.createBuffer();
      made.buf.push(b);
      gl.bindBuffer(gl.ARRAY_BUFFER, b);
      gl.bufferData(gl.ARRAY_BUFFER, data, gl.STATIC_DRAW);
      gl.enableVertexAttribArray(l);
      gl.vertexAttribPointer(l, size, type, norm, 0, 0);
    }
    return {g, vao, n};
  });

  gl.viewport(0, 0, W, H);
  gl.clearColor(0, 0, 0, 0);
  gl.bindFramebuffer(gl.FRAMEBUFFER, sum.fb);
  gl.clear(gl.COLOR_BUFFER_BIT);
  gl.frontFace(gl.CW);  // GX front faces wind clockwise on screen
  const blended = g => g.mat.layer === BLEND || (g.mat.fade ?? 1) < 1;
  const draw = ({g, vao, n}) => {
    const m = g.mat, smp = m.samplers[0], hasTex = !!smp && smp.texture in texs;
    if (g.cull === 0) { gl.enable(gl.CULL_FACE); gl.cullFace(gl.FRONT); }
    else if (g.cull === 1) { gl.enable(gl.CULL_FACE); gl.cullFace(gl.BACK); }
    else gl.disable(gl.CULL_FACE);
    gl.uniform1i(U('uHasTex'), hasTex ? 1 : 0);
    gl.uniform1i(U('uVertexClr'), m.color_src === 1 ? 1 : 0);
    gl.uniform1i(U('uInvertAlpha'), m.invert_alpha ? 1 : 0);
    gl.uniform4f(U('uMatClr'), ...m.color.map(c => c / 255));
    gl.uniform1i(U('uLayer'), m.layer);
    gl.uniform1f(U('uFade'), m.fade ?? 1);
    if (hasTex) { gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, texs[smp.texture]); gl.bindSampler(0, samplers[smp.wrap_s] || samplers[1]); }
    gl.bindVertexArray(vao);
    gl.drawArrays(gl.TRIANGLES, 0, n);
  };
  const QU = n => gl.getUniformLocation(quad, n);
  const offsets = jitters(samples, radius);
  const total = offsets.reduce((s, o) => s + o[2], 0);
  for (const [dx, dy, w] of offsets) {
    // the scene, shifted (dx, dy) pixels
    gl.bindFramebuffer(gl.FRAMEBUFFER, sample.fb);
    gl.useProgram(prog);
    // (the last sample's picture is still bound from adding it up: drawing an untextured part with it bound
    // is a feedback loop WebGL refuses, silently dropping that part from every sample after the first)
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D, null);
    gl.uniform2f(U('uJitter'), 2 * dx / W, 2 * dy / H);
    gl.enable(gl.DEPTH_TEST);
    gl.depthFunc(gl.LEQUAL);
    gl.depthMask(true);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    gl.enable(gl.BLEND);
    gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    draws.filter(d => !blended(d.g)).forEach(draw);
    gl.depthMask(false);
    draws.filter(d => blended(d.g)).forEach(draw);
    gl.depthMask(true);
    // added to the sum with its weight
    gl.bindFramebuffer(gl.FRAMEBUFFER, sum.fb);
    gl.useProgram(quad);
    gl.disable(gl.DEPTH_TEST); gl.disable(gl.CULL_FACE);
    gl.blendFunc(gl.ONE, gl.ONE);
    gl.bindSampler(0, null);
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D, sample.tex);
    gl.uniform1i(QU('uImg'), 0);
    gl.uniform1f(QU('uScale'), w / total);
    gl.uniform1i(QU('uFinal'), 0);
    gl.bindVertexArray(quadVao);
    gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
  }
  // the sum, as straight-alpha sRGB onto the canvas, then copied out
  gl.bindFramebuffer(gl.FRAMEBUFFER, null);
  gl.disable(gl.BLEND);
  gl.bindTexture(gl.TEXTURE_2D, sum.tex);
  gl.uniform1f(QU('uScale'), 1);
  gl.uniform1i(QU('uFinal'), 1);
  gl.clear(gl.COLOR_BUFFER_BIT);
  gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
  const out = document.createElement('canvas');
  out.width = W; out.height = H;
  out.getContext('2d').drawImage(canvas, 0, 0);
  made.fb.forEach(x => gl.deleteFramebuffer(x)); made.rb.forEach(x => gl.deleteRenderbuffer(x));
  made.tex.forEach(x => gl.deleteTexture(x)); made.buf.forEach(x => gl.deleteBuffer(x)); made.vao.forEach(x => gl.deleteVertexArray(x));
  return out;
}
