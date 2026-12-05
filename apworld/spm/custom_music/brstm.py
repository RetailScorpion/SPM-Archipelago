"""Writes (and reads) BRSTM music files laid out like Super Paper Mario's own (files/sound/*.brstm).

The game's songs are all: version 1.0, 1 track, 2 channels, DSP-ADPCM, 0x2000-byte blocks
(14336 samples), a seek table ("ADPC") entry every 0x400 bytes of a channel (1792 samples), one
loop. write_brstm() makes a file with that exact layout, looping the whole song.

DSP-ADPCM: 8-byte frames of 14 samples. The first byte picks one of the channel's 8 predictor
pairs (high 4 bits) and a scale (low 4 bits: 1 << s); each sample is then a signed 4-bit step:
    sample = ((step * scale) << 11) + c1 * last + c2 * before_last + 1024) >> 11, clamped to 16 bits
The encoder picks the 8 pairs to suit the song (a k-means on each frame's best predictor), then
for each frame the pair and scale that give the least error.

Pure Python (no numpy on the user's PC), so a song takes a while; song_converter.pyw encodes the two
channels at the same time.
"""

import struct

SAMPLES_PER_FRAME = 14
FRAME_BYTES = 8
BLOCK_BYTES = 0x2000
SAMPLES_PER_BLOCK = BLOCK_BYTES // FRAME_BYTES * SAMPLES_PER_FRAME  # 14336
SEEK_BYTES = 0x400
SAMPLES_PER_SEEK = SEEK_BYTES // FRAME_BYTES * SAMPLES_PER_FRAME  # 1792
FRAMES_PER_SEEK = SEEK_BYTES // FRAME_BYTES  # 128

# Frames used to choose the predictors (more is slower, barely better)
COEF_FRAMES = 40000
COEF_ROUNDS = 12
# Predictor pairs tried for real on each frame (the best guesses first; more is slower)
PAIRS_TRIED = 3


def _clamp16(v: int) -> int:
    return -32768 if v < -32768 else 32767 if v > 32767 else v


def _stable(a: float, b: float) -> tuple:
    """Keeps a predictor pair stable (|b| < 1, |a| < 1 - b), so errors die out instead of growing."""
    b = max(-0.999, min(0.999, b))
    limit = 0.999 - b
    a = max(-limit, min(limit, a))
    return a, b


def _frame_stats(x: list, start: int, end: int) -> tuple:
    """Sums for the least-squares predictor over x[start:end], using the real samples as history."""
    s0 = r1 = r2 = a11 = a12 = a22 = 0.0
    h1 = x[start - 1] if start >= 1 else 0
    h2 = x[start - 2] if start >= 2 else 0
    for i in range(start, end):
        v = x[i]
        s0 += v * v
        r1 += v * h1
        r2 += v * h2
        a11 += h1 * h1
        a12 += h1 * h2
        a22 += h2 * h2
        h2 = h1
        h1 = v
    return s0, r1, r2, a11, a12, a22


def _error(stats: tuple, a: float, b: float) -> float:
    s0, r1, r2, a11, a12, a22 = stats
    return s0 - 2 * (a * r1 + b * r2) + a * a * a11 + 2 * a * b * a12 + b * b * a22


def choose_coefs(x: list) -> list:
    """The channel's 8 predictor pairs, as 16 signed 16-bit numbers (c1, c2, c1, c2, ...)."""
    frames = len(x) // SAMPLES_PER_FRAME
    step = max(1, frames // COEF_FRAMES)
    stats = [_frame_stats(x, f * SAMPLES_PER_FRAME, (f + 1) * SAMPLES_PER_FRAME) for f in range(0, frames, step)]
    stats = [s for s in stats if s[0] > 0]
    pairs = [(0.0, 0.0), (0.9, 0.0), (1.8, -0.82), (1.5, -0.6), (1.95, -0.96), (1.2, -0.3), (0.5, 0.0), (1.7, -0.75)]
    for _ in range(COEF_ROUNDS):
        sums = [[0.0] * 5 for _ in pairs]
        for s in stats:
            best = min(range(len(pairs)), key=lambda k: _error(s, *pairs[k]))
            t = sums[best]
            t[0] += s[1]
            t[1] += s[2]
            t[2] += s[3]
            t[3] += s[4]
            t[4] += s[5]
        for k, (r1, r2, a11, a12, a22) in enumerate(sums):
            det = a11 * a22 - a12 * a12
            if det <= 1e-6 * max(1.0, a11 * a22):
                continue  # no frames (or no usable ones) chose this pair: kept as it was
            pairs[k] = _stable((r1 * a22 - r2 * a12) / det, (r2 * a11 - r1 * a12) / det)
    coefs = []
    for a, b in pairs:
        coefs += [_clamp16(round(a * 2048)), _clamp16(round(b * 2048))]
    return coefs


def _quantize(block: list, c1: int, c2: int, h1: int, h2: int) -> tuple:
    """One frame with one predictor pair, at the best scale: (error, scale index, steps, last, before_last)."""
    # The scale: big enough for the largest step (from the decoder's real history)
    p1, p2 = h1, h2
    biggest = 0
    for v in block:
        d = v - ((c1 * p1 + c2 * p2) >> 11)
        if d < 0:
            d = -d
        if d > biggest:
            biggest = d
        p2 = p1
        p1 = v
    s = 0
    while s < 12 and (7 << s) < biggest:
        s += 1
    best = None
    for scale_index in ((s, s + 1) if s < 12 else (s,)):
        scale = 1 << scale_index
        half = scale << 10
        whole = scale << 11
        q1, q2 = h1, h2
        err = 0
        steps = []
        for v in block:
            p = c1 * q1 + c2 * q2
            n = ((v << 11) - p + half) // whole
            if n > 7:
                n = 7
            elif n < -8:
                n = -8
            y = (((n * scale) << 11) + p + 1024) >> 11
            if y > 32767:
                y = 32767
            elif y < -32768:
                y = -32768
            err += (v - y) * (v - y)
            steps.append(n)
            q2 = q1
            q1 = y
        if best is None or err < best[0]:
            best = (err, scale_index, steps, q1, q2)
    return best


def encode_channel(x: list) -> tuple:
    """DSP-ADPCM for one channel (16-bit samples, a multiple of 14 long).
    Returns (coefs, data bytes, [(last, before_last) before each seek entry's first frame])."""
    coefs = choose_coefs(x)
    pairs = [(coefs[2 * k], coefs[2 * k + 1]) for k in range(8)]
    fpairs = [(c1 / 2048, c2 / 2048) for c1, c2 in pairs]
    out = bytearray()
    seek = []
    h1 = h2 = 0
    frames = len(x) // SAMPLES_PER_FRAME
    for f in range(frames):
        if f % FRAMES_PER_SEEK == 0:
            seek.append((h1, h2))
        i0 = f * SAMPLES_PER_FRAME
        block = x[i0:i0 + SAMPLES_PER_FRAME]
        # The pairs that predict this frame best from the real samples, each tried for real
        stats = _frame_stats(x, i0, i0 + SAMPLES_PER_FRAME)
        tries = sorted(range(8), key=lambda j: _error(stats, *fpairs[j]))[:PAIRS_TRIED]
        best = None
        for k in tries:
            result = _quantize(block, pairs[k][0], pairs[k][1], h1, h2)
            if best is None or result[0] < best[1][0]:
                best = (k, result)
        k, (_, scale_index, steps, h1, h2) = best
        out.append((k << 4) | scale_index)
        for j in range(0, SAMPLES_PER_FRAME, 2):
            out.append(((steps[j] & 0xF) << 4) | (steps[j + 1] & 0xF))
    return coefs, bytes(out), seek


def decode_channel(data: bytes, coefs: list, samples: int) -> list:
    """The samples of DSP-ADPCM data (for checking the encoder)."""
    out = []
    h1 = h2 = 0
    for f in range(0, len(data), FRAME_BYTES):
        ps = data[f]
        c1, c2 = coefs[2 * (ps >> 4)], coefs[2 * (ps >> 4) + 1]
        scale = 1 << (ps & 0xF)
        for j in range(SAMPLES_PER_FRAME):
            byte = data[f + 1 + j // 2]
            n = (byte >> 4) if j % 2 == 0 else (byte & 0xF)
            if n >= 8:
                n -= 16
            y = _clamp16((((n * scale) << 11) + c1 * h1 + c2 * h2 + 1024) >> 11)
            out.append(y)
            h2 = h1
            h1 = y
            if len(out) == samples:
                return out
    return out


def _pad(data: bytearray, n: int):
    while len(data) % n:
        data.append(0)


def write_brstm(channels: list, rate: int) -> bytes:
    """A looping 2-channel BRSTM of two equal-length lists of 16-bit samples."""
    assert len(channels) == 2 and len(channels[0]) == len(channels[1])
    total = len(channels[0])
    padded = [c + [0] * (-total % SAMPLES_PER_FRAME) for c in channels]
    return assemble([encode_channel(c) for c in padded], total, rate)


def assemble(encoded: list, total: int, rate: int, loop_start: int = 0, loop: bool = True) -> bytes:
    """The file, from encode_channel()'s results for each channel. It loops from its end back to
    loop_start, which must be on a block boundary (a multiple of SAMPLES_PER_BLOCK, like the game's
    own songs' loop starts), so the frame there and the history before it are known. With loop off
    (a fanfare), it plays once and stops, like the game's jingles."""
    assert loop_start % SAMPLES_PER_BLOCK == 0 and loop_start < total
    blocks = (total + SAMPLES_PER_BLOCK - 1) // SAMPLES_PER_BLOCK
    last_samples = total - (blocks - 1) * SAMPLES_PER_BLOCK
    last_size = (last_samples + SAMPLES_PER_FRAME - 1) // SAMPLES_PER_FRAME * FRAME_BYTES
    last_padded = (last_size + 0x1F) & ~0x1F
    nch = len(encoded)

    # HEAD: the same layout as the game's (offsets from HEAD + 8)
    head = bytearray(b"HEAD" + b"\0" * 4)
    head += struct.pack(">II", 0x01000000, 0x18) + struct.pack(">II", 0x01000000, 0x4C) + struct.pack(">II", 0x01000000, 0x5C)
    first_ps = encoded[0][1][0]
    head += struct.pack(">BBBBHHIIIIIIIIIII", 2, 1 if loop else 0, nch, 0, rate, 0, loop_start, total, 0, blocks, BLOCK_BYTES,
                        SAMPLES_PER_BLOCK, last_size, last_samples, last_padded, SEEK_BYTES, 4)
    head += struct.pack(">BBxx", 1, 0) + struct.pack(">II", 0x01000000, 0x58)
    head += struct.pack(">BBBx", nch, 0, 1)
    head += struct.pack(">Bxxx", nch)
    info_at = 0x5C + 4 + 8 * nch  # the channel refs, then each channel's ref to its ADPCM info
    for c in range(nch):
        head += struct.pack(">II", 0x01000000, info_at + c * 0x38)
    for c, (coefs, data, seek) in enumerate(encoded):
        head += struct.pack(">II", 0x01000000, info_at + c * 0x38 + 8)
        head += struct.pack(">16h", *coefs)
        ps = data[0]
        loop_ps = data[loop_start // SAMPLES_PER_FRAME * FRAME_BYTES]
        loop_h1, loop_h2 = seek[loop_start // SAMPLES_PER_SEEK]
        # gain; the start's frame header and history (none); the loop start's
        head += struct.pack(">HHhhHhhH", 0, ps, 0, 0, loop_ps, loop_h1, loop_h2, 0)
    _pad(head, 0x20)
    struct.pack_into(">I", head, 4, len(head))

    # ADPC: each channel's (last, before_last) at every seek point
    entries = total // SAMPLES_PER_SEEK + 1
    adpc = bytearray(b"ADPC" + b"\0" * 4)
    for e in range(entries):
        for _, _, seek in encoded:
            h1, h2 = seek[e] if e < len(seek) else seek[-1]
            adpc += struct.pack(">hh", h1, h2)
    _pad(adpc, 0x20)
    struct.pack_into(">I", adpc, 4, len(adpc))

    # DATA: the blocks, each channel's in turn
    data = bytearray(b"DATA" + b"\0" * 4) + struct.pack(">I", 0x18)
    _pad(data, 0x20)
    for b in range(blocks):
        for _, chdata, _ in encoded:
            start = b * BLOCK_BYTES
            if b < blocks - 1:
                data += chdata[start:start + BLOCK_BYTES]
            else:
                piece = chdata[start:start + last_size]
                data += piece + b"\0" * (last_padded - len(piece))
    struct.pack_into(">I", data, 4, len(data))

    head_at = 0x40
    adpc_at = head_at + len(head)
    data_at = adpc_at + len(adpc)
    struct.pack_into(">I", head, 0x18 + 8 + 0x10, data_at + 0x20)  # chunk 1's data offset
    out = bytearray(b"RSTM" + struct.pack(">HHIHH", 0xFEFF, 0x0100, data_at + len(data), 0x40, 2))
    out += struct.pack(">IIIIII", head_at, len(head), adpc_at, len(adpc), data_at, len(data))
    _pad(out, 0x40)
    return bytes(out + head + adpc + data)


def read_brstm(blob: bytes) -> dict:
    """The fields of a BRSTM laid out like the game's, and each channel's ADPCM data and coefs."""
    u32 = lambda o: struct.unpack_from(">I", blob, o)[0]
    hb = u32(0x10) + 8
    c1 = hb + u32(hb + 4)
    codec, loop, nch = blob[c1], blob[c1 + 1], blob[c1 + 2]
    rate = struct.unpack_from(">H", blob, c1 + 4)[0]
    loop_start, total, data_at, blocks, block_size, spb, last_size, last_samples, last_padded = struct.unpack_from(">9I", blob, c1 + 8)
    c3 = hb + u32(hb + 20)
    chans = []
    for c in range(nch):
        info = hb + u32(hb + u32(c3 + 4 + 8 * c + 4) + 4)
        coefs = list(struct.unpack_from(">16h", blob, info))
        data = bytearray()
        for b in range(blocks):
            size = block_size if b < blocks - 1 else last_padded
            at = data_at + b * block_size * nch + c * (size if b == blocks - 1 else block_size)
            data += blob[at:at + (block_size if b < blocks - 1 else last_size)]
        chans.append((coefs, bytes(data)))
    adpc_at = u32(0x18)
    return {"codec": codec, "loop": loop, "channels": nch, "rate": rate, "loop_start": loop_start,
            "total": total, "chans": chans, "adpc": blob[adpc_at + 8:adpc_at + u32(0x1C)]}
