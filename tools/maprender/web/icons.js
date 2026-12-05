// The viewer's icons, from the disc (checks.py extract_icons and bosses.py make_pictures, in the browser):
//   icons/<item>.png          an item's picture from the game's icon sheet (wicon.tpl; job.icons.textures)
//   icons/45.png              the Save Block, drawn from the disc's save block as the patcher does
//   icons/boss_<name>.png     each boss's model, front on in its idle pose (render_npcs.py), cut to the model
//                             and shrunk; Fracktail, Wracktail and Super Dimentio put together from parts
// The icons of our own (the Throne Room Key, the Progressive Wallet) ship with the tracker and are copied.
//
//   await renderIcons({disc, job, save, own: path => fetch(...) as a Blob})

import {decodeTpl} from './spmread.js';
import {parseModel, drawGroups} from './roomgl.js';
import {lanczosCanvas as lanczos} from './compose.js';
import {breather} from './render_all.js';

const png = canvas => new Promise((ok, fail) => canvas.toBlob(b => b ? ok(b) : fail(new Error('toBlob failed')), 'image/png'));
function canvasOf(w, h) { const c = document.createElement('canvas'); c.width = w; c.height = h; return c; }
function fromRgba(rgba, w, h) {
  const c = canvasOf(w, h);
  c.getContext('2d').putImageData(new ImageData(new Uint8ClampedArray(rgba), w, h), 0, 0);
  return c;
}

// ---- the Save Block (patcher.build_save_block_icon) ----

const BIG = 160, ICON_SIZE = 40, BOX = [8, 8, 153, 153], RADIUS = 20, BORDER = 6, BEVEL = 6, BEVEL_SHADE = 0.73;
const S_IN_MASK = [28, 19, 100, 111], S_AT = [52, 44], S_SCALE = 0.78, S_OUTLINE = 5;
const pyRound = v => { const f = Math.floor(v), r = v - f; return r > 0.5 || (r === 0.5 && f % 2) ? f + 1 : f; };
function* tileOrder(w, h) {
  for (let ty = 0; ty < h; ty += 4) for (let tx = 0; tx < w; tx += 4)
    for (let y = ty; y < ty + 4; y++) for (let x = tx; x < tx + 4; x++) yield [x, y];
}
function inRoundRect(x, y, x0, y0, x1, y1, r) {
  const px = x + 0.5, py = y + 0.5;
  if (!(x0 <= px && px < x1 && y0 <= py && py < y1)) return false;
  const cx = Math.min(Math.max(px, x0 + r), x1 - r), cy = Math.min(Math.max(py, y0 + r), y1 - r);
  return (px - cx) ** 2 + (py - cy) ** 2 <= r * r;
}
function distanceTo(inside, n) {  // about 3x the distance to the nearest set pixel (3/4 chamfer, two passes)
  const dist = inside.map(v => v ? 0 : 1e6);
  const steps = [[-1, 0, 3], [0, -1, 3], [-1, -1, 4], [1, -1, 4]];
  for (const forward of [true, false]) {
    for (let yi = 0; yi < n; yi++) for (let xi = 0; xi < n; xi++) {
      const y = forward ? yi : n - 1 - yi, x = forward ? xi : n - 1 - xi;
      let d = dist[y * n + x];
      for (let [dx, dy, cost] of steps) {
        if (!forward) { dx = -dx; dy = -dy; }
        const nx = x + dx, ny = y + dy;
        if (nx >= 0 && nx < n && ny >= 0 && ny < n && dist[ny * n + nx] + cost < d) d = dist[ny * n + nx] + cost;
      }
      dist[y * n + x] = d;
    }
  }
  return dist;
}
const rgb565 = v => { const r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31; return [(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)]; };
function toRgb5a3([r, g, b, a]) {
  if (a >= 0xE0) return 0x8000 | Math.floor(r * 31 / 255) << 10 | Math.floor(g * 31 / 255) << 5 | Math.floor(b * 31 / 255);
  return Math.floor(a * 7 / 255) << 12 | Math.floor(r / 17) << 8 | Math.floor(g / 17) << 4 | Math.floor(b / 17);
}
function fromRgb5a3(v) {
  if (v & 0x8000) { const r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31; return [Math.floor(r * 255 / 31), Math.floor(g * 255 / 31), Math.floor(b * 255 / 31), 255]; }
  return [((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17, Math.floor(((v >> 12) & 7) * 255 / 7)];
}
export function saveBlockIcon(tplData) {
  const dv = new DataView(tplData.buffer, tplData.byteOffset, tplData.byteLength);
  const count = dv.getUint32(4), table = dv.getUint32(8), pics = [];
  for (let i = 0; i < count; i++) { const h = dv.getUint32(table + 8 * i); pics.push([dv.getUint16(h), dv.getUint16(h + 2), dv.getUint32(h + 4), dv.getUint32(h + 8)]); }
  if (count !== 2 || pics[0].slice(0, 3).join() !== '128,128,3' || pics[1].slice(0, 3).join() !== '256,256,4')
    throw new Error("the save block's pictures aren't what was expected");
  const mask = new Uint8Array(128 * 128), rainbow = new Array(256 * 256);
  let i = 0;
  for (const [x, y] of tileOrder(128, 128)) mask[y * 128 + x] = tplData[pics[0][3] + 2 * i++];  // the transparency byte
  i = 0;
  for (const [x, y] of tileOrder(256, 256)) rainbow[y * 256 + x] = rgb565(dv.getUint16(pics[1][3] + 2 * i++));
  const letter = new Uint8Array(BIG * BIG), [sx0, sy0, sx1, sy1] = S_IN_MASK;
  for (let y = 0; y < pyRound((sy1 - sy0) * S_SCALE); y++) for (let x = 0; x < pyRound((sx1 - sx0) * S_SCALE); x++)
    if (mask[(sy0 + Math.trunc((y + 0.5) / S_SCALE)) * 128 + sx0 + Math.trunc((x + 0.5) / S_SCALE)] > 128) letter[(S_AT[1] + y) * BIG + S_AT[0] + x] = 1;
  const dist = distanceTo(letter, BIG), [x0, y0, x1, y1] = BOX, big = new Array(BIG * BIG);
  for (let y = 0; y < BIG; y++) for (let x = 0; x < BIG; x++) {
    if (!inRoundRect(x, y, x0, y0, x1, y1, RADIUS)) { big[y * BIG + x] = [0, 0, 0, 0]; continue; }
    let colour = [0, 0, 0], inset = BORDER;
    if (inRoundRect(x, y, x0 + inset, y0 + inset, x1 - inset, y1 - inset, RADIUS - inset)) {
      colour = rainbow[Math.min(255, Math.floor((y - y0) * 256 / (y1 - y0))) * 256 + Math.min(255, Math.floor((x - x0) * 256 / (x1 - x0)))];
      inset += BEVEL;
      if (!inRoundRect(x, y, x0 + inset, y0 + inset, x1 - inset, y1 - inset, RADIUS - inset)) colour = colour.map(c => Math.trunc(c * BEVEL_SHADE));
    }
    if (letter[y * BIG + x]) colour = [255, 255, 255];
    else if (dist[y * BIG + x] <= S_OUTLINE * 3) colour = [0, 0, 0];
    big[y * BIG + x] = [...colour, 255];
  }
  const scale = BIG / ICON_SIZE, rgba = new Uint8ClampedArray(ICON_SIZE * ICON_SIZE * 4);
  for (let y = 0; y < ICON_SIZE; y++) for (let x = 0; x < ICON_SIZE; x++) {
    const block = [];
    for (let dy = 0; dy < scale; dy++) for (let dx = 0; dx < scale; dx++) block.push(big[(y * scale + dy) * BIG + x * scale + dx]);
    const alpha = block.reduce((s, p) => s + p[3], 0);
    const colour = [0, 1, 2].map(k => alpha ? pyRound(block.reduce((s, p) => s + p[k] * p[3], 0) / alpha) : 0);
    rgba.set(fromRgb5a3(toRgb5a3([...colour, pyRound(alpha / block.length)])), (y * ICON_SIZE + x) * 4);  // as stored in the game
  }
  return fromRgba(rgba, ICON_SIZE, ICON_SIZE);
}

// ---- the boss models (render_npcs.py) ----

const PPU = 8;  // pixels per map unit, as the rooms

// A model drawn front on (looking down -z), cropped to its frame as Blender's: a canvas, or null with no model
async function drawModel(disc, model, hide = []) {
  if (!await disc.file(`a/${model}`)) return null;
  const [tpl, parts] = await parseModel(disc, model, hide);
  if (!parts.length) return null;
  const groups = new Map();
  for (const [mat, cull, mesh] of parts) {
    const key = `${mat.name}#${cull}`;
    if (!groups.has(key)) groups.set(key, {mat, cull, chunks: []});
    groups.get(key).chunks.push(mesh);
  }
  const lo = [Infinity, Infinity, Infinity], hi = [-Infinity, -Infinity, -Infinity];
  for (const [, , mesh] of parts) for (let i = 0; i < mesh.pos.length; i += 3)
    for (let k = 0; k < 3; k++) { lo[k] = Math.min(lo[k], mesh.pos[i + k]); hi[k] = Math.max(hi[k], mesh.pos[i + k]); }
  const width = hi[0] - lo[0] + 1, height = hi[1] - lo[1] + 1;  // half a unit round it
  const resX = Math.max(8, Math.ceil(width * PPU)), resY = Math.max(8, Math.ceil(height * PPU));
  const camera = {right: [1, 0, 0], up: [0, 1, 0], fwd: [0, 0, -1], midX: (lo[0] + hi[0]) / 2, midY: (lo[1] + hi[1]) / 2,
                  halfW: resX / PPU / 2, halfH: resY / PPU / 2, near: -hi[2] - 50, far: -lo[2] + 50};
  return drawGroups({info: {width: resX, height: resY}, camera, textures: tpl}, [...groups.values()], {samples: 16});
}

function alphaBox(c) {  // Pillow's getbbox on the alpha channel: [x0, y0, x1, y1) of the non-clear pixels, or null
  const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
  let x0 = c.width, y0 = c.height, x1 = -1, y1 = -1;
  for (let y = 0; y < c.height; y++) for (let x = 0; x < c.width; x++)
    if (d[(y * c.width + x) * 4 + 3]) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
  return x1 < 0 ? null : [x0, y0, x1 + 1, y1 + 1];
}
function crop(c, box = alphaBox(c)) {
  if (!box) return canvasOf(1, 1);
  const out = canvasOf(box[2] - box[0], box[3] - box[1]);
  out.getContext('2d').drawImage(c, box[0], box[1], out.width, out.height, 0, 0, out.width, out.height);
  return out;
}
function mirror(c) {
  const out = canvasOf(c.width, c.height), x = out.getContext('2d');
  x.setTransform(-1, 0, 0, 1, c.width, 0);
  x.drawImage(c, 0, 0);
  return out;
}
// Pillow's rotate(angle, expand=True): turned anticlockwise about its centre, on a canvas fitting its corners
function rotate(c, angle) {
  const a = angle * Math.PI / 180, cos = Math.cos(a), sin = Math.sin(a), w = c.width, h = c.height;
  const xs = [], ys = [];
  for (const [x, y] of [[0, 0], [w, 0], [w, h], [0, h]]) {
    const dx = x - w / 2, dy = y - h / 2;
    xs.push(cos * dx + sin * dy); ys.push(-sin * dx + cos * dy);
  }
  const nw = Math.ceil(Math.max(...xs)) - Math.floor(Math.min(...xs)), nh = Math.ceil(Math.max(...ys)) - Math.floor(Math.min(...ys));
  const out = canvasOf(nw, nh), x = out.getContext('2d');
  x.imageSmoothingQuality = 'high';
  x.translate(nw / 2, nh / 2);
  x.rotate(-a);
  x.drawImage(c, -w / 2, -h / 2);
  return out;
}

async function parts(disc, names) {
  const out = [];
  for (const n of names) {
    const c = await drawModel(disc, n);
    if (!c) throw new Error(`no model ${n}`);
    out.push(crop(c));
  }
  return out;
}

// Fracktail or Wracktail as in its intro (bosses.py dragon_picture)
async function dragonPicture(disc, prefix, body) {
  const segs = await parts(disc, body.map(p => `${prefix}_${p}`)), [head] = await parts(disc, [`${prefix}_hed`]);
  const step = segs[0].width * 0.8, n = segs.length, pts = [[0, 0]];
  for (let i = 0; i < n; i++) {
    const a = (95 - 95 * (i / (n - 1)) ** 1.8) * Math.PI / 180, [x, y] = pts[pts.length - 1];
    pts.push([x + step * Math.cos(a), y - step * Math.sin(a)]);
  }
  const height = -Math.min(...pts.map(p => p[1])), size = Math.trunc(height + step * 8);
  const canvas = canvasOf(size, size), ctx = canvas.getContext('2d');
  const ox = Math.trunc(size / 2), oy = size - Math.trunc(step * 2);
  const paste = (img, anchor, angle, at) => {
    const r = angle ? rotate(img, angle) : img;
    const ax = anchor[0] - img.width / 2, ay = anchor[1] - img.height / 2, a = angle * Math.PI / 180;
    const rx = ax * Math.cos(a) + ay * Math.sin(a), ry = -ax * Math.sin(a) + ay * Math.cos(a);
    ctx.drawImage(r, pyRound(at[0] - r.width / 2 - rx), pyRound(at[1] - r.height / 2 - ry));
  };
  for (let i = n - 1; i >= 0; i--) {
    const [x0, y0] = pts[i], [x1, y1] = pts[i + 1];
    paste(segs[i], [0, segs[i].height * 0.45], Math.atan2(y0 - y1, x1 - x0) * 180 / Math.PI, [ox + x0, oy + y0]);
  }
  paste(mirror(head), [head.width * 0.15, head.height * 0.57], 0, [ox + pts[n][0], oy + pts[n][1]]);
  return mirror(crop(crop(canvas, [0, 0, size, oy])));
}

// Super Dimentio from his head, torso, boots and fists (bosses.py super_dimentio_picture)
async function superDimentioPicture(disc, names) {
  const [head, torso, boot, fistL, fistR] = await parts(disc, names);
  const c = canvasOf(torso.width + 2 * fistL.width + 400, head.height + torso.height + boot.height + 400), x = c.getContext('2d');
  const cx = Math.trunc(c.width / 2), top = head.height - Math.trunc(head.height * 0.12);
  const feet = top + Math.trunc(torso.height * 0.85), gap = Math.trunc(torso.width * 0.05);
  x.drawImage(boot, cx - boot.width - gap, feet);
  x.drawImage(mirror(boot), cx + gap, feet);
  x.drawImage(head, cx - Math.trunc(head.width / 2), 0);
  x.drawImage(torso, cx - Math.trunc(torso.width / 2), top);
  const fy = top + Math.trunc(torso.height * 0.25);
  x.drawImage(mirror(fistL), cx - Math.trunc(torso.width / 2) - Math.trunc(fistL.width * 0.75), fy);
  x.drawImage(fistR, cx + Math.trunc(torso.width / 2) - Math.trunc(fistR.width * 0.25), fy);
  return crop(c);
}

// Pillow's thumbnail size (keeps the aspect, never grows)
function thumbSize(w, h, size) {
  let x = size, y = size;
  if (x >= w && y >= h) return [w, h];
  const aspect = w / h;
  const pick = (v, key) => Math.max([Math.floor(v), Math.ceil(v)].reduce((a, b) => key(b) < key(a) ? b : a), 1);
  if (x / y >= aspect) x = pick(y * aspect, n => Math.abs(aspect - n / y));
  else y = pick(x / aspect, n => n === 0 ? 0 : Math.abs(aspect - x / n));
  return [x, y];
}

export async function bossPicture(disc, job, pic) {
  let c;
  if (pic.model.startsWith('dragon:')) c = await dragonPicture(disc, pic.model.slice(7), job.bosses.dragon_body);
  else if (pic.model === 'super_dimentio') c = await superDimentioPicture(disc, job.bosses.super_dimentio);
  else {
    c = await drawModel(disc, pic.model, pic.hide);
    if (!c) throw new Error(`no model ${pic.model}`);
    c = crop(c);
  }
  const [w, h] = thumbSize(c.width, c.height, job.bosses.size);
  return w === c.width && h === c.height ? c : lanczos(c, w, h);
}

// ---- all of them ----

export async function renderIcons({disc, job, save, own, progress = () => {}}) {
  const failed = [], {textures, save_block: saveBlock} = job.icons;
  const tasks = [];
  tasks.push(['icons', async () => {
    const tpl = decodeTpl(await disc.file('wicon.tpl'));
    for (const [item, t] of Object.entries(textures))
      await save(`icons/${item}.png`, await png(fromRgba(tpl[t].rgba, tpl[t].width, tpl[t].height)));
  }]);
  tasks.push(['save block', async () => save(`icons/${saveBlock}.png`, await png(saveBlockIcon(await disc.file('a/MOBJ_save_block-'))))]);
  for (const [item, path] of Object.entries(job.icons.own))
    tasks.push([item, async () => save(`icons/${item}.png`, await own(path))]);
  for (const pic of job.bosses.pictures)
    tasks.push([pic.name, async () => save(`icons/boss_${pic.name}.png`, await png(await bossPicture(disc, job, pic)))]);
  let done = 0;
  for (const [name, run] of tasks) {
    progress(done, tasks.length, name);
    try { await run(); } catch (e) { failed.push({name, error: String(e && e.message || e)}); }
    done++;
    await breather();
  }
  progress(done, tasks.length, null);
  return {made: tasks.length - failed.length, failed};
}
