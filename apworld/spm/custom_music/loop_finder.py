"""Finds where a song can loop, from the music itself (used by convert.py).

A produced song usually repeats some of its audio exactly: a chorus comes round again as the same
recording. A loop can jump from inside the later copy back to the same place in the earlier one, and
the music carries on as if nothing happened. The jump has to be inside a true copy: a verse sung over
the same backing as an earlier one, or a sung line against an instrumental at the same volume, is
only similar, and jumping there cuts into the middle of a different lyric (user, 2026-11-29, on the
first versions, which compared loudness alone). So:

 1. Spectra (spectrum.py): every 0.05 s, the energy in 24 bands from 100 Hz to 3.8 kHz, in dB.
 2. Search, every 0.5 s (the spectra averaged in blocks): for each gap L, the difference between each
    block and the one L later (the bands' average difference in dB, smoothed over 2 s), against the
    song's typical difference between two random places. A run where it stays under STRICT (30%) of
    typical for at least 8 s is a true copy; failing any, under LOOSE (40%) for at least 16 s.
    Gaps are tried from the longest down (user, 2026-11-29: "start searching from outside in, so
    that the loop is as close to the beginning and end of a song as possible"); the first gap with
    such a run, and the gaps up to 2 s inside it, are compared, and the longest copy wins. Loops are
    at least 30 s (a full song shouldn't loop one riff).
 3. The loop: the gap is refined to 0.05 s, then the song jumps from the middle of the run's later
    copy (B) back to the same place in the earlier one (A = B - L), so the copy is identical on both
    sides of the jump. B must come before any fade-out.
 4. To the sample: A is moved (by up to 0.1 s) to where the waveform before B best lines up with the
    one before A, and the last 50 ms before B are crossfaded into the audio before A, so it doesn't
    click.

A song that ends with a fade-out is tried first another way (user, 2026-11-30): the fade is where the
song was about to repeat, so the 8 s before the fade must have an identical copy earlier (the
earliest one is used), and the fade's first 4 s must match what follows that copy in shape (the
spectrum with its loudness taken out, since the fade only turns it down). Then the song jumps from
where the fade starts back to that copy, and carries on at full volume. The loudness only shows a
fade a few dB in, so the jump may also be up to 12 s before the measured start (the latest that
matches); and a last chorus sung a little differently has no strict copy, so a looser one (LOOSE over
16 s) is tried after (user, 2026-12-01). Without a fade, or a copy for it, the rules above apply.

If there's no true copy, the song loops whole: from its end (its silence at the end cut off) back to
its start. Pure Python, no numpy: about 15 s for a 5-minute song.

find_loop_test() checks it on the game's own songs, whose loop points are known.
"""

import math
import random

from . import spectrum

BLOCK = 10                  # spectra (0.05 s) per search block (0.5 s)
MIN_LOOP_SECONDS = 30.0
TEST_MIN_LOOP_SECONDS = 6.0
SMOOTH_BLOCKS = 4           # 2 s
STRICT = (0.30, 8.0)        # (fraction of the typical difference, shortest run in seconds)
LOOSE = (0.40, 16.0)
INSIDE_SECONDS = 2.0        # gaps this much inside the first good one are compared with it
REFINE = 10                 # spectra either side of the block gap tried when refining (0.5 s)
FADE_DB = 6.0               # B must be at most this much below the song's middle loudness
CROSSFADE_SECONDS = 0.05
SILENCE_DB = -60.0          # quieter than this at the very end is cut off
# A fade-out: the song's end at least FADE_OUT_DB below its middle loudness, falling (never rising by more
# than FADE_SWELL_DB) from the last point within FADE_START_DB of it, over FADE_SECONDS
FADE_OUT_DB = 12.0
FADE_START_DB = 3.0
FADE_SWELL_DB = 2.0
FADE_SECONDS = (3.0, 30.0)
FADE_BEFORE_SECONDS = 8.0   # the music before the fade must have an identical copy earlier,
FADE_AFTER_SECONDS = 4.0    # and the fade's start must match what follows that copy, in shape
FADE_SHAPE = 0.35           # (fraction of the typical shape difference)
FADE_ROUGH = 1.6            # the 0.5 s search lets through this much more, for the 0.05 s check
FADE_EARLIER_SECONDS = 12.0  # how much before the measured fade start the jump may be


def _distance(a: list, b: list) -> float:
    total = 0.0
    for x, y in zip(a, b):
        total += abs(x - y)
    return total / len(a)


def _blocks(spec: list) -> list:
    n = len(spec[0])
    out = []
    for i in range(0, len(spec) - BLOCK + 1, BLOCK):
        out.append([sum(spec[i + k][b] for k in range(BLOCK)) / BLOCK for b in range(n)])
    return out


def _typical(blocks: list) -> float:
    """The middle difference between two random places in the song (the same every time)."""
    rnd = random.Random(1)
    n = len(blocks)
    values = sorted(_distance(blocks[rnd.randrange(n)], blocks[rnd.randrange(n)]) for _ in range(3000))
    return values[len(values) // 2] or 1.0


def _runs(diffs: list, limit: float, shortest: int) -> list:
    """[(start, end)] where the smoothed difference stays at or under `limit` for `shortest` or more."""
    out = []
    if len(diffs) < SMOOTH_BLOCKS:
        return out
    total = sum(diffs[:SMOOTH_BLOCKS])
    start = None
    count = len(diffs) - SMOOTH_BLOCKS + 1
    for s in range(count + 1):
        good = s < count and total / SMOOTH_BLOCKS <= limit
        if good and start is None:
            start = s
        elif not good and start is not None:
            end = s - 1 + SMOOTH_BLOCKS
            if end - start >= shortest:
                out.append((start, end))
            start = None
        if s < count - 1:
            total += diffs[s + SMOOTH_BLOCKS] - diffs[s]
    return out


def _search(blocks: list, loud: list, quiet_floor: float, min_loop: float, tier: tuple):
    """(mean difference, block gap, run start, run end) of the loop, or None."""
    n = len(blocks)
    typical = _typical(blocks)
    limit = tier[0] * typical
    shortest = int(tier[1] / (BLOCK * spectrum.HOP))
    min_gap = int(min_loop / (BLOCK * spectrum.HOP))
    inside = int(INSIDE_SECONDS / (BLOCK * spectrum.HOP))
    best = None
    stop = None
    for gap in range(n - shortest, min_gap - 1, -1):
        if stop is not None and gap < stop:
            break
        diffs = [_distance(blocks[t], blocks[t + gap]) for t in range(n - gap)]
        for start, end in _runs(diffs, limit, shortest):
            middle = (start + end) // 2 + gap
            if middle >= n or loud[middle] < quiet_floor:
                continue  # in a fade-out
            mean = sum(diffs[start:end]) / (end - start)
            if stop is None:
                stop = gap - inside
            # The longest copy wins (a long stretch of identical audio is surely a reused part, not
            # a look-alike); the same length, the closer one
            key = (end - start, -mean)
            if best is None or key > best[0]:
                best = (key, (mean, gap, start, end))
    return best[1] if best else None


def _refine(spec: list, gap: int, start: int, end: int) -> int:
    """The gap in spectra (0.05 s) that matches best over the run."""
    first, last = start * BLOCK, end * BLOCK
    best = None
    for g in range(gap * BLOCK - REFINE, gap * BLOCK + REFINE + 1):
        top = min(last, len(spec) - g)
        if top - first < BLOCK:
            continue
        mean = sum(_distance(spec[t], spec[t + g]) for t in range(first, top, 2)) / len(range(first, top, 2))
        if best is None or mean < best[0]:
            best = (mean, g)
    return best[1] if best else gap * BLOCK


def _align(mono: list, a: int, b: int, rate: int) -> int:
    """A moved (by up to 0.1 s) so the waveform before B lines up best with the one before A."""
    def corr(x, y):
        sxy = sxx = syy = 0.0
        for p, q in zip(x, y):
            sxy += p * q
            sxx += p * p
            syy += q * q
        return sxy / math.sqrt(sxx * syy) if sxx and syy else 0.0
    reach = int(rate * 0.1)
    step = 8
    def small(start, count):
        return [sum(mono[i:i + step]) for i in range(start, start + count * step, step)]
    span = 512
    target = small(b - span * step, span)
    best_off, best_c = 0, -2.0
    for off in range(-reach, reach + 1, step):
        if a + off - span * step < 0 or a + off > len(mono):
            continue
        c = corr(target, small(a + off - span * step, span))
        if c > best_c:
            best_off, best_c = off, c
    n = 4096
    target = mono[b - n:b]
    centre = best_off
    for off in range(centre - step, centre + step + 1):
        if a + off - n < 0:
            continue
        c = corr(target, mono[a + off - n:a + off])
        if c > best_c:
            best_off, best_c = off, c
    return a + best_off


def _fade_start(loud: list, middle: float, last: int):
    """The block where the song's fade-out starts, or None if it doesn't end with one."""
    sm = [sum(loud[max(0, i - SMOOTH_BLOCKS + 1):i + 1]) / len(loud[max(0, i - SMOOTH_BLOCKS + 1):i + 1])
          for i in range(len(loud))]
    last = min(last, len(sm) - 1)
    if last < 0 or sm[last] > middle - FADE_OUT_DB:
        return None
    start = last
    while start > 0 and sm[start] < middle - FADE_START_DB:
        start -= 1
    seconds = (last - start) * BLOCK * spectrum.HOP
    if not FADE_SECONDS[0] <= seconds <= FADE_SECONDS[1]:
        return None
    lowest = sm[start]
    for i in range(start, last + 1):  # falling all the way: no swell back up on the way down
        lowest = min(lowest, sm[i])
        if sm[i] > lowest + FADE_SWELL_DB:
            return None
    return start


def _shape(block: list) -> list:
    """A block's spectrum with its loudness taken out (a fade only turns the loudness down)."""
    mean = sum(block) / len(block)
    return [v - mean for v in block]


def _fade_loop(blocks: list, shapes: list, spec: list, fade: int, min_loop: float, limits: tuple,
               before_seconds: float):
    """The spectra gap from the music before the fade back to its earliest identical copy, or None.
    The search is in 0.5 s blocks, loosely (FADE_ROUGH times the limits), and each gap that passes is
    lined up to 0.05 s (a copy between two blocks compares a little out of step) and checked again
    against the real limits."""
    before = int(before_seconds / (BLOCK * spectrum.HOP))
    after = int(FADE_AFTER_SECONDS / (BLOCK * spectrum.HOP))
    if fade - before < 0 or fade + after > len(blocks):
        return None
    limit, shape_limit = limits
    min_gap = int(min_loop / (BLOCK * spectrum.HOP))
    inside = int(INSIDE_SECONDS / (BLOCK * spectrum.HOP))

    def block_at(frame: int) -> list:  # a block's worth of spectra starting at any 0.05 s step
        n = len(spec[0])
        return [sum(spec[frame + k][b] for k in range(BLOCK)) / BLOCK for b in range(n)]

    def fine(gap: int):  # (pre, post) at a gap in spectra
        pre = post = 0.0
        for t in range(fade - before, fade):
            pre += _distance(block_at(t * BLOCK), block_at(t * BLOCK - gap))
        for t in range(fade, fade + after):
            post += _distance(_shape(block_at(t * BLOCK)), _shape(block_at(t * BLOCK - gap)))
        return pre / before, post / after

    best = None
    for gap in range(fade - before, min_gap - 1, -1):  # the earliest copy first
        if best is not None and gap * BLOCK < best[1] - inside * BLOCK:
            break
        pre = sum(_distance(blocks[t], blocks[t - gap]) for t in range(fade - before, fade)) / before
        if pre > FADE_ROUGH * limit:
            continue
        post = sum(_distance(shapes[t], shapes[t - gap]) for t in range(fade, fade + after)) / after
        if post > FADE_ROUGH * shape_limit:
            continue
        for g in range(gap * BLOCK - REFINE, gap * BLOCK + REFINE + 1):
            if (fade - before) * BLOCK - g < 0:
                continue
            pre_f, post_f = fine(g)
            if pre_f <= limit and post_f <= shape_limit and (best is None or pre_f < best[0]):
                best = (pre_f, g)
    return best[1] if best else None


def find_loop(left: list, right: list, rate: int, min_loop: float = MIN_LOOP_SECONDS) -> tuple:
    """(loop start, loop end, description) in samples. loop end = where the song should be cut."""
    mono = [(p + q) >> 1 for p, q in zip(left, right)]
    end = _trimmed_end(mono)
    spec = spectrum.spectra(mono, rate)
    if len(spec) < 4 * BLOCK:
        return 0, end, "too short to look for a repeat: loops the whole song"
    blocks = _blocks(spec)
    loud = [sum(b) / len(b) for b in blocks]
    middle = sorted(loud)[len(loud) // 2]
    hop = spectrum.hop_samples(rate)
    # A song that fades out: from where the fade starts back to the earliest copy of the music before
    # it, so the song carries on at full volume instead of fading (user, 2026-11-30)
    fade = _fade_start(loud, middle, end // (BLOCK * hop) - 1)
    if fade is not None:
        shapes = [_shape(block) for block in blocks]
        typical, shape_typical = _typical(blocks), _typical(shapes)
        # The loudness only shows the fade once it has dropped a few dB; the music may already be
        # turning down (or its last line ending) a few seconds before. So a jump a little earlier is
        # tried too, the latest one that matches winning (user, 2026-12-01: Ark, Keep Your Faith and
        # the instrumental Wake Up found no match at the measured start).
        # A last chorus sung a little differently from the earlier one has no strict copy; then a
        # looser one (LOOSE, over 16 s, as in the search below) is tried (Keep Your Faith).
        for tier, scale in ((STRICT, 1.0), (LOOSE, LOOSE[0] / STRICT[0])):
            limits = (tier[0] * typical, FADE_SHAPE * scale * shape_typical)
            before = max(FADE_BEFORE_SECONDS, tier[1])
            for earlier in range(int(FADE_EARLIER_SECONDS / (BLOCK * spectrum.HOP)) + 1):
                fine_gap = _fade_loop(blocks, shapes, spec, fade - earlier, min_loop, limits, before)
                if fine_gap is not None:
                    b = min((fade - earlier) * BLOCK * hop, end)
                    a = _align(mono, b - fine_gap * hop, b, rate)
                    where = "where it starts fading out" if earlier == 0 else                         f"{earlier * BLOCK * spectrum.HOP:.1f} s before it starts fading out"
                    close = "" if tier is STRICT else ", copy"
                    return a, b, f"loops {_time(b, rate)} ({where}{close}) back to {_time(a, rate)}"
    for name, tier in (("close copy", STRICT), ("copy", LOOSE)):
        found = _search(blocks, loud, middle - FADE_DB, min_loop, tier)
        if found is None:
            continue
        mean, gap, start, end_block = found
        fine_gap = _refine(spec, gap, start, end_block)
        b =((start + end_block) // 2 + gap) * BLOCK * hop
        b = min(b, end)
        a = _align(mono, b - fine_gap * hop, b, rate)
        copy = (end_block - start) * BLOCK * spectrum.HOP
        return a, b, f"loops {_time(b, rate)} back to {_time(a, rate)} ({name}, {copy:.0f} s long)"
    return 0, end, "no repeat found: loops the whole song"


def _trimmed_end(mono: list) -> int:
    """The end of the song without its silence at the end."""
    floor = 32768 * 10 ** (SILENCE_DB / 20)
    end = len(mono)
    while end > 1 and abs(mono[end - 1]) < floor:
        end -= 1
    return end


def _time(samples: int, rate: int) -> str:
    tenths = round(samples / rate * 10)  # (rounded first, so 3:59.96 shows as 4:00.0, not 3:60.0)
    return f"{tenths // 600}:{tenths % 600 / 10:04.1f}"


def apply_loop(channels: list, start: int, end: int, rate: int, block: int) -> tuple:
    """The channels cut at the loop end, with the crossfade, and silence put before the song so the
    loop start falls on a block boundary (as in the game's own songs). Returns (channels, loop start)."""
    n = min(int(rate * CROSSFADE_SECONDS), start)
    out = []
    for c in channels:
        c = c[:end]
        if start > 0 and n > 0:
            for k in range(n):
                t = (k + 1) / n  # 0 -> 1 over the last n samples before the loop end
                i = end - n + k
                c[i] = int(round(c[i] * (1 - t) + c[start - n + k] * t))
        out.append(c)
    if start == 0:
        return out, 0
    pad = -start % block
    return [[0] * pad + c for c in out], start + pad


def find_loop_test(files: list):
    """Checks the finder on the game's songs: each played intro + body + body again, so the right loop
    is (total - loop start) long. Prints what it found and what the game uses."""
    import time

    from . import brstm
    for path in files:
        r = brstm.read_brstm(open(path, "rb").read())
        chans = [brstm.decode_channel(d, c, r["total"]) for c, d in r["chans"]]
        ls, total = r["loop_start"], r["total"]
        two = [c + c[ls:] for c in chans]
        t = time.time()
        a, b, text = find_loop(two[0], two[1], r["rate"], TEST_MIN_LOOP_SECONDS)
        length = total - ls
        found = b - a
        ok = abs(found - length) < r["rate"] * 0.05
        print(f"{path.split('/')[-1]}: {text}; length {found} vs game {length} {'OK' if ok else 'DIFFERENT'}"
              f" ({time.time() - t:.0f} s)")
