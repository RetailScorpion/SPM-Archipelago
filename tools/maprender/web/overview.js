// The viewer's area overviews (overview/<area>.png), drawn over the room pictures this PC made. overview.py
// lays each area out and writes down every drawing step (its Recorder: overview_draw.json, no pictures in it);
// this replays them: the room pictures shrunk into place, their frames and names, the lines between doors, the
// door dots and elevator arrows, and the labels of exits to other areas.
//
//   await renderOverviews({draw, load: async path => ImageBitmap, save: async (path, blob) => ..., progress})

import {breather} from './render_all.js';

const png = canvas => new Promise((ok, fail) => canvas.toBlob(b => b ? ok(b) : fail(new Error('toBlob failed')), 'image/png'));
const rgb = c => `rgb(${c[0]},${c[1]},${c[2]})`;

// Text as Pillow draws it: (x, y) is the top of the font's ascender; the outline round the letters first
function text(ctx, x, y, str, [size, ascent], fill, stroke, strokeFill) {
  ctx.font = `bold ${size}px Arial, "Liberation Sans", sans-serif`;
  ctx.textBaseline = 'alphabetic';
  if (stroke) {
    ctx.lineJoin = 'round';
    ctx.lineWidth = 2 * stroke;
    ctx.strokeStyle = rgb(strokeFill);
    ctx.strokeText(str, x, y + ascent);
  }
  ctx.fillStyle = rgb(fill);
  ctx.fillText(str, x, y + ascent);
}

async function drawArea(ops, load) {
  const [, W, H, bg] = ops[0];
  const canvas = document.createElement('canvas');
  canvas.width = W; canvas.height = H;
  const ctx = canvas.getContext('2d');
  ctx.fillStyle = rgb(bg);
  ctx.fillRect(0, 0, W, H);
  ctx.imageSmoothingEnabled = true;
  ctx.imageSmoothingQuality = 'high';
  for (const op of ops.slice(1)) {
    const kind = op[0];
    if (kind === 'room') {
      const [, path, x, y, w, h] = op;
      const img = await load(path);
      ctx.drawImage(img, x, y, w, h);
      if (img.close) img.close();
    } else if (kind === 'text') {
      const [, [x, y], str, font, fill, stroke, strokeFill] = op;
      text(ctx, x, y, str, font, fill, stroke, strokeFill);
    } else if (kind === 'rect') {  // Pillow's box takes in both ends
      const [, [x0, y0, x1, y1], outline] = op;
      ctx.strokeStyle = rgb(outline);
      ctx.lineWidth = 1;
      ctx.strokeRect(x0 + 0.5, y0 + 0.5, x1 - x0, y1 - y0);
    } else if (kind === 'line') {
      const [, [[x0, y0], [x1, y1]], fill, width] = op;
      ctx.strokeStyle = rgb(fill);
      ctx.lineWidth = width;
      ctx.lineCap = 'butt';
      ctx.beginPath(); ctx.moveTo(x0 + 0.5, y0 + 0.5); ctx.lineTo(x1 + 0.5, y1 + 0.5); ctx.stroke();
    } else if (kind === 'ellipse') {
      const [, [x0, y0, x1, y1], fill, outline] = op;
      const cx = (x0 + x1 + 1) / 2, cy = (y0 + y1 + 1) / 2, rx = (x1 - x0 + 1) / 2, ry = (y1 - y0 + 1) / 2;
      ctx.beginPath(); ctx.ellipse(cx, cy, rx, ry, 0, 0, 2 * Math.PI);
      ctx.fillStyle = rgb(fill); ctx.fill();
      ctx.beginPath(); ctx.ellipse(cx, cy, rx - 0.5, ry - 0.5, 0, 0, 2 * Math.PI);
      ctx.strokeStyle = rgb(outline); ctx.lineWidth = 1; ctx.stroke();
    } else if (kind === 'polygon') {
      const [, pts, fill, outline, width] = op;
      ctx.beginPath();
      pts.forEach(([x, y], i) => i ? ctx.lineTo(x + 0.5, y + 0.5) : ctx.moveTo(x + 0.5, y + 0.5));
      ctx.closePath();
      ctx.fillStyle = rgb(fill); ctx.fill();
      ctx.save(); ctx.clip();  // Pillow's outline lies inside the shape
      ctx.strokeStyle = rgb(outline); ctx.lineWidth = 2 * width; ctx.lineJoin = 'miter'; ctx.stroke();
      ctx.restore();
    } else if (kind === 'upright') {  // a label drawn on its own, turned a quarter anticlockwise, pasted at (px, py)
      const [, [px, py], [w, h], [ox, oy], str, font, fill, stroke, strokeFill] = op;
      const t = document.createElement('canvas');
      t.width = w; t.height = h;
      text(t.getContext('2d'), ox, oy, str, font, fill, stroke, strokeFill);
      ctx.save();
      ctx.translate(px, py + w);
      ctx.rotate(-Math.PI / 2);
      ctx.drawImage(t, 0, 0);
      ctx.restore();
    }
  }
  return canvas;
}

export async function renderOverviews({draw, load, save, progress = () => {}}) {
  const failed = [], areas = Object.keys(draw);
  let done = 0;
  for (const area of areas) {
    progress(done, areas.length, area);
    try {
      const canvas = await drawArea(draw[area], load);
      await save(`overview/${area}.png`, await png(canvas));
      canvas.width = canvas.height = 0;  // (frees its memory now: some are 50 million pixels)
    } catch (e) {
      failed.push({area, error: String(e && e.message || e)});
    }
    done++;
    await breather();
  }
  progress(done, areas.length, null);
  return {made: areas.length - failed.length, failed};
}
