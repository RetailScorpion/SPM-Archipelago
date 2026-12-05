// A room's finished picture, as render.py composite() makes it: its background layers behind the model on
// black, then the arrows; and each lock's own picture cut from the locks-only drawing (cut_locks).

// Pillow's LANCZOS resize, to the same weights and rounding (render.py resizes the layers with it, and which
// way a background carries on past its ends depends on its edge rows' colours, sometimes to within one):
// premultiplied (RGBA -> RGBa), horizontal pass then vertical, 8-bit in between, 22-bit fixed-point weights.
function coeffs(inSize, outSize) {
  const scale = inSize / outSize, filterscale = Math.max(scale, 1), support = 3 * filterscale, ss = 1 / filterscale;
  const lanczos = x => {
    if (x <= -3 || x >= 3) return 0;
    const sinc = v => v === 0 ? 1 : Math.sin(Math.PI * v) / (Math.PI * v);
    return sinc(x) * sinc(x / 3);
  };
  const out = [];
  for (let xx = 0; xx < outSize; xx++) {
    const center = (xx + 0.5) * scale;
    const xmin = Math.max(Math.trunc(center - support + 0.5), 0), xmax = Math.min(Math.trunc(center + support + 0.5), inSize) - xmin;
    const k = [];
    let ww = 0;
    for (let x = 0; x < xmax; x++) { const w = lanczos((x + xmin - center + 0.5) * ss); k.push(w); ww += w; }
    out.push([xmin, k.map(w => { const v = ww ? w / ww : w; return Math.trunc(v * (1 << 22) + (v < 0 ? -0.5 : 0.5)); })]);
  }
  return out;
}
function pass(src, sw, sh, dw, dh, horizontal) {
  const out = new Uint8ClampedArray(dw * dh * 4), cs = coeffs(horizontal ? sw : sh, horizontal ? dw : dh);
  for (let y = 0; y < dh; y++) for (let x = 0; x < dw; x++) {
    const [first, k] = cs[horizontal ? x : y], o = (y * dw + x) * 4;
    for (let c = 0; c < 4; c++) {
      let s = 1 << 21;
      for (let j = 0; j < k.length; j++) s += src[((horizontal ? y : first + j) * sw + (horizontal ? first + j : x)) * 4 + c] * k[j];
      out[o + c] = Math.min(255, Math.max(0, Math.floor(s / (1 << 22))));
    }
  }
  return out;
}
function lanczosResize(rgba, sw, sh, dw, dh) {
  let d = new Uint8ClampedArray(rgba.length);
  for (let i = 0; i < rgba.length; i += 4) {  // RGBA -> RGBa (Pillow's rounding)
    const a = rgba[i + 3];
    for (let c = 0; c < 3; c++) { const t = rgba[i + c] * a + 128; d[i + c] = (t + (t >> 8)) >> 8; }
    d[i + 3] = a;
  }
  let w = sw, h = sh;
  if (dw !== sw) { d = pass(d, w, h, dw, h, true); w = dw; }
  if (dh !== sh) { d = pass(d, w, h, w, dh, false); h = dh; }
  for (let i = 0; i < d.length; i += 4) {  // RGBa -> RGBA
    const a = d[i + 3];
    for (let c = 0; c < 3; c++) d[i + c] = a ? Math.min(255, Math.trunc(255 * d[i + c] / a)) : 0;
  }
  return d;
}
// A layer (decoded texture) resized as a canvas, its pixels kept as .rgba
function resized(t, w, h) {
  const rgba = w === t.width && h === t.height ? new Uint8ClampedArray(t.rgba) : lanczosResize(t.rgba, t.width, t.height, w, h);
  const c = document.createElement('canvas');
  c.width = w; c.height = h;
  c.getContext('2d').putImageData(new ImageData(rgba, w, h), 0, 0);
  c.rgba = rgba;
  return c;
}
// A canvas resized as Pillow's LANCZOS does (the boss pictures' thumbnails)
export function lanczosCanvas(c, w, h) {
  const t = {width: c.width, height: c.height, rgba: c.getContext('2d').getImageData(0, 0, c.width, c.height).data};
  return resized(t, w, h);
}
const roundEven = v => { const f = Math.floor(v), r = v - f; return r > 0.5 || (r === 0.5 && f % 2) ? f + 1 : f; };  // Python's round
function rowStats(c, y) {  // average colour (rounded as Python does) and whether the row is fully opaque
  const w = c.width, d = c.rgba.subarray(y * w * 4, (y + 1) * w * 4);
  const s = [0, 0, 0, 0];
  let minA = 255;
  for (let i = 0; i < d.length; i += 4) { for (let k = 0; k < 4; k++) s[k] += d[i + k]; minA = Math.min(minA, d[i + 3]); }
  return {mean: s.map(v => roundEven(v / w)), solid: minA === 255};
}

// One background layer for an outdoor room: one screen tall, repeated sideways, its bottom where the bottom of
// the game's screen is with the camera over the main floor (render.py bg_band)
function bgBand(layer, info, job, w, h) {
  const ppu = info.ppu, r0 = info.right[0], [u0, u1] = info.up;
  const lh = Math.max(1, Math.round(job.bg_band_screen * u1 * ppu));
  const lw = Math.max(1, Math.round(layer.width * lh / layer.height));
  const l = resized(layer, lw, lh);
  const yTop = info.main_floor + job.bg_band_eye + job.bg_band_screen / 2;
  const top = Math.round((info.y0 - info.x0 / r0 * u0 - yTop * u1) * ppu);
  const slant = u0 / r0, pad = Math.floor(Math.abs(slant) * w) + 2;
  const strip = document.createElement('canvas');
  strip.width = w; strip.height = h + 2 * pad;
  const sx = strip.getContext('2d');
  const rt = rowStats(l, 0), rb = rowStats(l, lh - 1);
  const repeat = rt.solid && rb.solid && [0, 1, 2].reduce((s, k) => s + Math.abs(rt.mean[k] - rb.mean[k]), 0) <= 30;
  const t = top + pad;
  for (let x = 0; x < w; x += lw) {
    sx.drawImage(l, x, t);
    if (repeat) {
      for (let y = t - lh; y > -lh; y -= lh) sx.drawImage(l, x, y);
      for (let y = t + lh; y < strip.height; y += lh) sx.drawImage(l, x, y);
    }
  }
  const fill = (c, y0, y1) => { sx.fillStyle = `rgba(${c[0]},${c[1]},${c[2]},${c[3] / 255})`; sx.fillRect(0, y0, w, y1 - y0); };
  if (!repeat && rt.solid && t > 0) fill(rt.mean, 0, t);
  if (!repeat && rb.solid && t + lh < strip.height) fill(rb.mean, t + lh, strip.height);
  // output (px, py) shows strip (px, py + pad + px * slant)
  const out = document.createElement('canvas');
  out.width = w; out.height = h;
  const ox = out.getContext('2d');
  ox.imageSmoothingEnabled = true;
  ox.setTransform(1, -slant, 0, 1, 0, -pad);
  ox.drawImage(strip, 0, 0);
  return out;
}

function drawArrows(ctx, arrows, ppu) {
  if (!arrows || !arrows.length) return;
  const width = Math.max(3, Math.round(ppu * 0.4)), head = Math.max(10, Math.round(ppu * 1.6));
  for (const [outline, w, grow] of [['rgb(20,20,20)', width + 4, 2], ['#fff', width, 0]])
    for (const [x0, y0, x1, y1] of arrows) {
      const ang = Math.atan2(y1 - y0, x1 - x0), h = head + grow;
      const bx = x1 - Math.cos(ang) * h, by = y1 - Math.sin(ang) * h;
      ctx.strokeStyle = ctx.fillStyle = outline;
      ctx.lineWidth = w;
      ctx.beginPath(); ctx.moveTo(x0, y0); ctx.lineTo(bx, by); ctx.stroke();
      const tip = [x1 + Math.cos(ang) * grow, y1 + Math.sin(ang) * grow];
      const side = [Math.cos(ang + Math.PI / 2) * h * 0.6, Math.sin(ang + Math.PI / 2) * h * 0.6];
      ctx.beginPath(); ctx.moveTo(...tip); ctx.lineTo(bx + side[0], by + side[1]); ctx.lineTo(bx - side[0], by - side[1]); ctx.fill();
    }
}

// The finished room picture (opaque): backgrounds, brightness, model, arrows
export function compose(built, model, job) {
  const {info} = built, w = info.width, h = info.height, room = info.room;
  const out = document.createElement('canvas');
  out.width = w; out.height = h;
  const ctx = out.getContext('2d');
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, w, h);
  const layers = built.backgrounds;  // decoded textures (width, height, rgba)
  let tile = (job.bg_tile || []).some(p => room.startsWith(p));
  if (!tile && !info.indoor && info.main_floor !== null && !(job.bg_stretch || []).some(p => room.startsWith(p))) {
    for (const l of layers) ctx.drawImage(bgBand(l, info, job, w, h), 0, 0);
  } else {
    for (const l of layers) {
      const lh = tile ? Math.min(h, Math.round(job.bg_screen * info.ppu)) : h;
      const lw = Math.max(1, Math.round(l.width * lh / l.height));
      const r = resized(l, lw, lh);
      const ys = [];
      if (tile) for (let y = h - lh; y > -lh; y -= lh) ys.push(y); else ys.push(0);
      const strip = document.createElement('canvas');  // (each layer whole, then over the ones before)
      strip.width = w; strip.height = h;
      const st = strip.getContext('2d');
      for (const y of ys) for (let x = 0; x < w; x += lw) st.drawImage(r, x, y);
      ctx.drawImage(strip, 0, 0);
    }
  }
  const bright = Object.entries(job.bg_brightness || {}).find(([p]) => room.startsWith(p));
  if (bright) {  // PIL Brightness: every channel scaled
    const img = ctx.getImageData(0, 0, w, h), d = img.data, k = bright[1];
    for (let i = 0; i < d.length; i += 4) { d[i] *= k; d[i + 1] *= k; d[i + 2] *= k; }
    ctx.putImageData(img, 0, 0);
  }
  ctx.drawImage(model, 0, 0);
  drawArrows(ctx, info.arrows, info.ppu);
  return out;
}

// Each lock's picture, cut round its position from the locks-only drawing: [{lock, canvas, left, top}].
// Sets the lock's 'img', 'left', 'top' in the room info, as render.py does.
export function cutLocks(built, sheet) {
  const {info} = built, out = [];
  if (!info.locks || !info.locks.length || !sheet) return out;
  const r = Math.round(8 * info.ppu), sx = sheet.getContext('2d');
  for (const lock of info.locks) {
    const x = Math.round(lock.px[0]), y = Math.round(lock.px[1]);
    const box = [Math.max(0, x - r), Math.max(0, y - r), Math.min(sheet.width, x + r), Math.min(sheet.height, y + r)];
    const bw = box[2] - box[0], bh = box[3] - box[1];
    if (bw <= 0 || bh <= 0) continue;
    const d = sx.getImageData(box[0], box[1], bw, bh).data;
    let x0 = bw, y0 = bh, x1 = -1, y1 = -1;
    for (let yy = 0; yy < bh; yy++) for (let xx = 0; xx < bw; xx++)
      if (d[(yy * bw + xx) * 4 + 3]) { x0 = Math.min(x0, xx); y0 = Math.min(y0, yy); x1 = Math.max(x1, xx); y1 = Math.max(y1, yy); }
    if (x1 < 0) continue;
    const c = document.createElement('canvas');
    c.width = x1 - x0 + 1; c.height = y1 - y0 + 1;
    c.getContext('2d').drawImage(sheet, box[0] + x0, box[1] + y0, c.width, c.height, 0, 0, c.width, c.height);
    const name = `${info.room}_${lock.name}.png`;
    Object.assign(lock, {img: `rooms/locks/${name}`, left: box[0] + x0, top: box[1] + y0});
    out.push({lock, name, canvas: c, left: lock.left, top: lock.top});
  }
  return out;
}
