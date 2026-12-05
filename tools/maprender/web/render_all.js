// Renders every room picture the viewer shows, straight from the disc, into the file layout it reads:
//   rooms/<room>.png          the finished room (render.py composite)
//   rooms/locks/<room>_<lock>.png   each lock's own picture (render.py cut_locks)
// The viewer page itself (viewer.html, made by overview.py when the APworld is built) carries everything
// else: the room graph, the checks and the area layouts, in these pictures' pixels. Their frames come out the
// same as the Blender build's, so the two always line up.
//
//   await renderAll({disc, job, scripts, save: async (path, blob) => ..., progress: (done, total, room) => ...})

import {buildRoom, drawGroups} from './roomgl.js';
import {compose, cutLocks} from './compose.js';

// A pause for the page to update between pictures. (Not setTimeout: browsers hold timers to one a second in a
// page that's in the background, which made a full render several times slower.)
export const breather = () => new Promise(r => { const c = new MessageChannel(); c.port1.onmessage = () => r(); c.port2.postMessage(0); });

const png = canvas => new Promise((ok, fail) => canvas.toBlob(b => b ? ok(b) : fail(new Error('toBlob failed')), 'image/png'));

export async function renderAll({disc, job, scripts, save, progress = () => {}, rooms = null}) {
  // a stage image takes its room's frame: rooms first, then their stage images
  const all = rooms || [...job.rooms, ...Object.keys(job.variants)];
  const order = [...all.filter(r => !job.variants[r]), ...all.filter(r => job.variants[r])];
  const frames = {}, failed = [];
  let done = 0;
  for (const room of order) {
    progress(done, order.length, room);
    try {
      const base = job.variants[room];
      if (base && !frames[base]) frames[base] = (await buildRoom(base, disc, job, scripts, frames)).info;
      const built = await buildRoom(room, disc, job, scripts, frames);
      frames[room] = built.info;
      if (built.info.error) throw new Error(built.info.error);
      const model = drawGroups(built, built.groups);
      const pieces = built.lockGroups.length ? cutLocks(built, drawGroups(built, built.lockGroups)) : [];
      await save(`rooms/${room}.png`, await png(compose(built, model, job)));
      for (const p of pieces) await save(`rooms/locks/${p.name}`, await png(p.canvas));
    } catch (e) {
      failed.push({room, error: String(e && e.message || e)});
    }
    done++;
    await breather();  // let the page draw its progress
  }
  progress(done, order.length, null);
  return {rendered: order.length - failed.length, failed};
}
