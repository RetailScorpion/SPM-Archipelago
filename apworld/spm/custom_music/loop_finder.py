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
16 s) is tried after (user, 2026-12-01). A jump more than LEVEL_DB quieter than where it lands is
not taken: the fade has already begun there, and the song would dip before every loop (2026-12-06:
19 Twilight Princess rips did). Without a fade, or a copy for it, the rules above apply.

Before all that, a gamerip is looked for (user, 2026-12-06, on the Twilight Princess songs): music
recorded from a game is its intro, then the game's loop played twice, then a fade, so the whole loop is
copied, far longer than any look-alike. Every gap is tried, roughly in half blocks and then the longest
few to 0.05 s (a copy between two blocks compares out of step), and the longest copy wins if it covers
at least half its gap and all of it (or 20 s). A loop under 30 s, down to 10 s, needs the whole gap
copied and the copy to be a quarter of the song (a short game loop, not a riff). The loop then starts
2.5 s into the copy and plays once, as in the game, far from the fade; its length is measured to the
sample from the waveform at 5 places along the copy, the middle answer winning, and the start lined
up with the jump by up to 15 ms (a recording drifts a little between loops). Checked against the
loop lengths in Twilight Princess's own sequences and streams: 97 of its 106 rips right (39 before),
and the game's own songs (find_loop_test) 95 of 98 (55 before).

If there's no true copy, the song loops every section but the first (user, 2026-12-06, on Twilight
Princess's Argorok battle, a 43 s cue that builds, breaks down, builds again and ends on a hit): B is
up to 4 s before its ending (where its fade starts, or where it last stands at its usual loudness, before
a final hit rings out), and A near where its first section ends (the first moment, at least 3 s in,
where the 2 s of music after it differ from the 2 s before by twice the song's usual change; with none,
or none leaving 40% of the song looped, only a quiet start is left out). Of those, the pair whose music
around them matches best is the jump. Only if even that can't be found does the song loop whole: from
its end (its silence at the end cut off) back to its start. Pure Python, no numpy: about 15 s for a 5-minute song.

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
# The whole loop repeating (a gamerip): a copy at least BODY_SHARE of its gap long, and the whole gap
# (less FULL_SLACK_SECONDS, the copy's ends being blurred by the smoothing) or BODY_SECONDS if that's
# shorter. A gap under MIN_LOOP_SECONDS, down to SHORT_LOOP_SECONDS, needs the whole gap copied and
# the copy to be SONG_SHARE of the song.
BODY_SHARE = 0.5
BODY_SECONDS = 20.0
FULL_SLACK_SECONDS = 2.0
SHORT_LOOP_SECONDS = 10.0
SONG_SHARE = 0.25
BODY_ROUGH = 1.3            # the rough search (in half blocks) lets through this much more,
BODY_ROUGH_SHARE = 0.7      # and copies this much shorter than needed,
BODY_CANDIDATES = 8         # and this many of the longest are looked at to the 0.05 s
BODY_MARGIN_SECONDS = 2.5   # the loop starts this far into the copy
EXACT_PLACES = 5            # places along the copy where the gap is measured to the sample,
SEAM_SECONDS = 0.015        # then the loop start is lined up at the jump itself by up to this much
LEVEL_DB = 1.5              # a fade-out jump may be at most this much quieter than where it lands
# A song that never repeats (no copy found): it loops every section but the first
SECTION_SECONDS = 2.0       # the music this long before and after a moment is compared for a change,
SECTION_PEAK = 2.0          # and a change this many times the song's typical change starts a section
INTRO_MIN_SECONDS = 3.0     # the first section is at least this long
ENDING_SECONDS = 4.0        # B is looked for this far before the song's ending (fade, or final hit),
ENDING_CLEAR_SECONDS = 0.5  # and at least this far before it
INTRO_REACH_SECONDS = 2.0   # A is looked for this far either side of the first section's end,
MATCH_SECONDS = 1.5         # where the music this long either side best matches the music around B
SECTION_SHARE = 0.4         # the loop is at least this share of the song before B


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


def _half_blocks(spec: list) -> list:
    """Blocks starting every half block (0.25 s): [2 * t] is blocks[t]."""
    n = len(spec[0])
    half = BLOCK // 2
    out = []
    for i in range(0, len(spec) - BLOCK + 1, half):
        out.append([sum(spec[i + k][b] for k in range(BLOCK)) / BLOCK for b in range(n)])
    return out


def _body_repeat(spec: list, blocks: list, halves: list, min_loop: float):
    """(gap in spectra, run start, run end in blocks, tier name) where the whole loop plays twice, or
    None. A gamerip's loop is copied whole, far longer than any look-alike, so the longest copy wins
    (the same length, the shorter gap: its multiples copy less). Every gap is tried roughly, in half
    blocks (BODY_ROUGH times the limits), and the BODY_CANDIDATES longest copies are tried again to the
    0.05 s, at both limits (STRICT, LOOSE): a copy between two blocks compares out of step."""
    n = len(blocks)
    typical = _typical(blocks)
    seconds = BLOCK * spectrum.HOP
    tiers = [(name, tier[0] * typical, int(tier[1] / seconds)) for name, tier in (("close copy", STRICT), ("copy", LOOSE))]
    shortest = tiers[0][2]
    min_gap = int(2 * min(min_loop, SHORT_LOOP_SECONDS) / seconds)

    def need(span):  # in blocks
        out = max(BODY_SHARE * span, min(span, BODY_SECONDS / seconds) - FULL_SLACK_SECONDS / seconds)
        if span * seconds < min_loop:  # shorter than a loop should be: only if it's most of the song
            out = max(out, span - FULL_SLACK_SECONDS / seconds, SONG_SHARE * n)
        return out

    rough = []
    for gap in range(min_gap, 2 * n):
        count = (len(halves) - gap + 1) // 2
        if count <= shortest:
            break
        diffs = [_distance(halves[2 * t], halves[2 * t + gap]) for t in range(count)]
        runs = _runs(diffs, BODY_ROUGH * tiers[1][1], shortest)
        run = max((e - s for s, e in runs), default=0)
        if run >= BODY_ROUGH_SHARE * need(gap / 2):
            rough.append((run, gap))
    rough.sort(reverse=True)
    picked = []
    for run, gap in rough:  # the longest, at least a second apart
        if all(abs(gap - g) > 4 for g in picked):
            picked.append(gap)
        if len(picked) == BODY_CANDIDATES:
            break
    prefix = [[0.0] * len(spec[0])]
    for frame in spec:
        prefix.append([p + v for p, v in zip(prefix[-1], frame)])

    def block_at(f):  # the block of spectra starting at any 0.05 s step
        return [(q - p) / BLOCK for p, q in zip(prefix[f], prefix[f + BLOCK])]
    best = None
    for gap in picked:
        centre = gap * BLOCK // 2
        closest = None
        for g in range(centre - BLOCK, centre + BLOCK + 1):  # the gap that matches best, to 0.05 s
            count = (len(spec) - BLOCK - g) // BLOCK + 1
            if count <= shortest:
                continue
            diffs = [_distance(blocks[t], block_at(t * BLOCK + g)) for t in range(count)]
            low = sorted(diffs)[:max(1, int(need(g / BLOCK)))]  # over the copy's length: its best part
            mean = sum(low) / len(low)
            if closest is None or mean < closest[0]:
                closest = (mean, g, diffs)
        if closest is None:
            continue
        _, g, diffs = closest
        for name, limit, least in tiers:
            for start, end in _runs(diffs, limit, least):
                if end - start >= need(g / BLOCK) and (best is None or end - start > best[2] - best[1]):
                    best = (g, start, end, name)
    return best


def _exact_gap(mono: list, gap: int, first: int, last: int, rate: int) -> int:
    """The gap in samples, to the sample, from the waveform inside the copy (first..last, in samples):
    at EXACT_PLACES places along it, half a second lined up with the one about `gap` later (by up to
    0.15 s); the middle answer wins (a place with a held chord can line up anywhere)."""
    step = 8
    reach = int(rate * 0.15)
    width = rate // 2

    def small(start, count):
        return [sum(mono[i:i + step]) for i in range(start, start + count * step, step)]

    def corr(x, y):
        sxy = sxx = syy = 0.0
        for p, q in zip(x, y):
            sxy += p * q
            sxx += p * p
            syy += q * q
        return sxy / math.sqrt(sxx * syy) if sxx and syy else 0.0
    places = [int(first + (last - first) * (k + 1) / (EXACT_PLACES + 1)) for k in range(EXACT_PLACES)]
    places = [t for t in places if t + gap + reach + width <= len(mono)]
    if not places:
        return gap
    found = []
    for t in places:
        ref = small(t, width // step)
        coarse = max((corr(ref, small(t + gap + off, width // step)), gap + off)
                     for off in range(-reach, reach + 1, step))[1]
        ref = mono[t:t + 4096]
        found.append(max((corr(ref, mono[t + o:t + o + 4096]), o) for o in range(coarse - step, coarse + step + 1))[1])
    found.sort()
    return found[len(found) // 2]


def _seam(mono: list, a: int, b: int, rate: int) -> int:
    """A moved by up to SEAM_SECONDS so the waveform around it lines up best with the one around B: a
    recording drifts by a few ms from one loop to the next, and the jump should be seamless right there,
    not only on average."""
    half = int(rate * 0.125)
    reach = int(rate * SEAM_SECONDS)
    if a - reach - half < 0 or b + half > len(mono):
        return a
    target = mono[b - half:b + half]

    def corr(off):
        x = mono[a + off - half:a + off + half]
        sxy = sxx = syy = 0.0
        for p, q in zip(x, target):
            sxy += p * q
            sxx += p * p
            syy += q * q
        return sxy / math.sqrt(sxx * syy) if sxx and syy else 0.0
    off = max(range(-reach, reach + 1, 4), key=corr)
    return a + max(range(off - 3, off + 4), key=corr)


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
        # already turned down: the song would get quieter before every jump
        level = sum(sum(blocks[t]) - sum(blocks[t - gap]) for t in range(fade - before, fade))
        if level / (before * len(blocks[0])) < -LEVEL_DB:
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
    halves = _half_blocks(spec)
    # The whole loop repeats (a gamerip): the loop starts just after the intro and plays once, as in
    # the game, so the jump is nowhere near the rip's fade-out
    found = _body_repeat(spec, blocks, halves, min_loop)
    if found is not None:
        gap, start, end_block, name = found
        first = start * BLOCK * hop
        last = min((end_block - 1) * BLOCK * hop, end - gap * hop)
        exact = _exact_gap(mono, gap * hop, first, last, rate)
        a = first + int(BODY_MARGIN_SECONDS * rate)
        b = min(a + exact, end)
        a = _seam(mono, a, b, rate)
        copy = (end_block - start) * BLOCK * spectrum.HOP
        return a, b, f"loops {_time(b, rate)} back to {_time(a, rate)} (the whole loop repeats, {name} {copy:.0f} s long)"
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
    found = _section_loop(spec, middle, fade, end // hop)
    if found is not None:
        a, b = found[0] * hop, min(found[1] * hop, end)
        a = _seam(mono, a, b, rate)
        return a, b, (f"loops {_time(b, rate)} back to {_time(a, rate)} (no repeat: every section but the "
                      f"first, {found[2]})")
    return 0, end, "no repeat found: loops the whole song"


def _section_loop(spec: list, middle: float, fade, last: int):
    """For a song that never repeats (a short game cue that builds and ends, say): (A, B, how) in
    spectra, looping every section but the first, or None. B is just before the ending, A near where the
    first section ends, the pair whose music around them matches best (user, 2026-12-06, on Twilight
    Princess's Argorok battle: "loop through all sections except the first intro part")."""
    n = len(spec[0])
    last = min(last, len(spec))
    # The ending: the fade-out's start, or where the music last stands at its usual loudness (the
    # final hit rings out after it)
    level = [sum(f) / n for f in spec[:last]]
    run = int(0.5 / spectrum.HOP)
    smooth = [sum(level[max(0, i - run + 1):i + 1]) / (i + 1 - max(0, i - run + 1)) for i in range(len(level))]
    ending = len(smooth) - 1
    while ending > 0 and smooth[ending] < middle - FADE_START_DB:
        ending -= 1
    if fade is not None:
        ending = min(ending, fade * BLOCK)
    # Sections: where the music before a moment differs most from the music after it
    w = int(SECTION_SECONDS / spectrum.HOP)
    prefix = [[0.0] * n]
    for f in spec:
        prefix.append([p + v for p, v in zip(prefix[-1], f)])

    def mean(a, b):
        return [(q - p) / (b - a) for p, q in zip(prefix[a], prefix[b])]
    step = int(0.25 / spectrum.HOP)
    change = [(t, _distance(mean(t - w, t), mean(t, t + w))) for t in range(w, ending - w, step)]
    if not change:
        return None
    typical = sorted(c for _, c in change)[len(change) // 2] or 1.0
    b_first = ending - int(ENDING_SECONDS / spectrum.HOP)
    b_last = ending - int(ENDING_CLEAR_SECONDS / spectrum.HOP)
    intro = None
    for i in range(1, len(change) - 1):
        t, c = change[i]
        if t * spectrum.HOP < INTRO_MIN_SECONDS or c < SECTION_PEAK * typical:
            continue
        if c >= change[i - 1][1] and c >= change[i + 1][1]:
            intro, how = t, f"the first ends near {t * spectrum.HOP:.1f} s"
            break
    longest = int(b_last * (1 - SECTION_SHARE))
    if intro is None or intro > longest:
        # One section: only the quiet start is left out
        intro = 0
        while intro < longest and smooth[intro] < middle - FADE_OUT_DB / 2:
            intro += 1
        how = "one section, its quiet start left out" if intro else "one section"
    m = int(MATCH_SECONDS / spectrum.HOP)
    reach = int(INTRO_REACH_SECONDS / spectrum.HOP)
    best = None
    for b in range(max(b_first, m), b_last):
        for a in range(max(m, intro - reach), min(intro + reach, b - int(SHORT_LOOP_SECONDS / 2 / spectrum.HOP)) + 1):
            if b + m > len(spec):
                break
            d = sum(_distance(spec[a + k], spec[b + k]) for k in range(-m, m, 2))
            if best is None or d < best[0]:
                best = (d, a, b)
    if best is None:
        return None
    return best[1], best[2], how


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
