"""New sound effects for the game's sound archive (files/sound/wiimario_snd.brsar), made from MIDI files.

The game has no music instruments (its music is all streamed), but its sound effect banks hold
instruments its own sound effect "sequences" play notes on. A sequence is a little program of notes and
waits (an RSEQ file). This turns a MIDI file into one, playing on one of those instruments, and adds it
to the archive as a new sound. Nothing of the game's is bundled: the instruments stay in the player's
own archive, and only the MIDI files (bin/) and this code are ours.

How the archive is laid out (NW4R "RSAR"; every offset in INFO is from INFO's start + 8):
  - INFO: tables of sounds, banks, files and groups. A sequence sound names its RSEQ file, the bank its
    instrument is in and where in the file it starts.
  - FILE: the groups' data, one after another: each group's files, then its wave data. The game loads a
    group whole, so a new file goes into the group its bank is in, after that group's other files.
New table entries go at the end of INFO (each table is copied there with the new entries on the end,
and the old one is left unused); the FILE data after the new files moves along by their size.

Uses only Python's standard library (it runs in the Archipelago Launcher).
"""

import struct

# ---- MIDI files -> notes ----

def read_midi(data: bytes) -> list:
    """The notes in a standard MIDI file: [(start in seconds, key, velocity, length in seconds)], all
    channels together, in time order. Only notes and tempo changes matter."""
    if data[:4] != b"MThd":
        raise ValueError("not a MIDI file")
    _, tracks, division = struct.unpack(">HHH", data[8:14])
    if division & 0x8000:
        raise ValueError("SMPTE time MIDI files aren't supported")
    pos = 8 + struct.unpack(">I", data[4:8])[0]
    events = []  # (tick, kind, a, b): kind "tempo" (microseconds per beat) or "on"/"off" (key, velocity)
    for _ in range(tracks):
        if data[pos:pos + 4] != b"MTrk":
            raise ValueError("bad MIDI track")
        end = pos + 8 + struct.unpack(">I", data[pos + 4:pos + 8])[0]
        p, tick, status = pos + 8, 0, 0
        while p < end:
            delta = 0
            while True:
                b = data[p]; p += 1
                delta = (delta << 7) | (b & 0x7F)
                if not b & 0x80:
                    break
            tick += delta
            if data[p] & 0x80:
                status = data[p]; p += 1
            if status == 0xFF:
                kind, length = data[p], data[p + 1]
                if kind == 0x51:
                    events.append((tick, "tempo", int.from_bytes(data[p + 2:p + 5], "big"), 0))
                p += 2 + length
            elif status in (0xF0, 0xF7):
                length = 0
                while True:
                    b = data[p]; p += 1
                    length = (length << 7) | (b & 0x7F)
                    if not b & 0x80:
                        break
                p += length
            else:
                kind = status & 0xF0
                size = 1 if kind in (0xC0, 0xD0) else 2
                a, b = data[p], (data[p + 1] if size == 2 else 0)
                p += size
                if kind == 0x90 and b:
                    events.append((tick, "on", a, b))
                elif kind == 0x80 or (kind == 0x90 and not b):
                    events.append((tick, "off", a, 0))
        pos = end
    events.sort(key=lambda e: (e[0], e[1] != "tempo", e[1] == "on"))
    # ticks -> seconds through the tempo changes
    seconds, last_tick, tempo = 0.0, 0, 500000
    held, notes = {}, []
    for tick, kind, a, b in events:
        seconds += (tick - last_tick) * tempo / 1e6 / division
        last_tick = tick
        if kind == "tempo":
            tempo = a
        elif kind == "on":
            held[a] = (seconds, b)
        elif a in held:
            start, velocity = held.pop(a)
            notes.append((start, a, velocity, seconds - start))
    return sorted(notes)


# ---- Notes -> an RSEQ file ----

SEQ_TEMPO = 240           # beats per minute; the game counts 48 ticks a beat, so a tick is 1/192 s
SEQ_TICKS_PER_SECOND = SEQ_TEMPO * 48 / 60


def _vlq(v: int) -> bytes:
    out = [v & 0x7F]
    v >>= 7
    while v:
        out.insert(0, (v & 0x7F) | 0x80)
        v >>= 7
    return bytes(out)


def build_rseq(notes: list, program: int, transpose: int, volume: int = 127) -> bytes:
    """An RSEQ file playing `notes` (read_midi's list) on one track with the bank's `program`, every key
    moved by `transpose`. The sequence starts at offset 3 (after its track allocation, which the sound's
    own settings give), like the game's."""
    code = bytearray()
    code += b"\xFE\x00\x01"                           # allocate track 0
    code += b"\xC7\x00"                               # notes don't wait: waits are separate
    code += b"\xE1" + struct.pack(">H", SEQ_TEMPO)    # tempo
    code += bytes([0x81, program])                    # instrument
    code += bytes([0xC1, volume, 0xC0, 0x40, 0xC4, 0x00])  # volume, pan middle, no pitch bend
    now = 0
    end = 0
    for start, key, velocity, length in notes:
        t = round(start * SEQ_TICKS_PER_SECOND)
        if t > now:
            code += b"\x80" + _vlq(t - now)
            now = t
        ticks = max(1, round(length * SEQ_TICKS_PER_SECOND))
        k = key + transpose
        if not 0 <= k <= 127:
            raise ValueError(f"key {key} is out of range after moving it by {transpose}")
        code += bytes([k, velocity]) + _vlq(ticks)
        end = max(end, t + ticks)
    if end > now:
        code += b"\x80" + _vlq(end - now)            # let the last note finish
    code += b"\xFF"                                   # end
    while len(code) % 4:
        code += b"\x00"
    data = b"DATA" + struct.pack(">II", 12 + len(code), 12) + bytes(code)
    labl = b"LABL" + struct.pack(">II", 12, 0)        # no labels: the sound says where to start
    size = 0x20 + len(data) + len(labl)
    header = b"RSEQ" + struct.pack(">HHIHH", 0xFEFF, 0x0100, size, 0x20, 2)
    header += struct.pack(">IIII", 0x20, len(data), 0x20 + len(data), len(labl))
    return header + data + labl


# ---- Adding sequence sounds to the archive ----

class _Archive:
    def __init__(self, data: bytes):
        self.d = bytearray(data)
        if self.d[:4] != b"RSAR":
            raise ValueError("not a sound archive")
        self.symb, _, self.info, self.info_size, self.file, self.file_size = struct.unpack(">6I", self.d[0x10:0x28])
        self.base = self.info + 8

    def u32(self, o): return struct.unpack(">I", self.d[o:o + 4])[0]
    def ref(self, o): return self.u32(o + 4)          # an INFO reference: (type, data type, 0) then offset

    def table(self, off):
        o = self.base + off
        return [self.ref(o + 4 + 8 * i) for i in range(self.u32(o))]


def _ref(off: int) -> bytes:
    return struct.pack(">BBHI", 1, 0, 0, off)


def add_seq_sounds(archive: bytes, rseqs: list, like_sound: int) -> tuple:
    """Adds each RSEQ file in `rseqs` as a new sequence sound set up like the archive's sound number
    `like_sound` (same player, volume, priority, bank and group). Returns (new archive, new sound numbers)."""
    a = _Archive(archive)
    d = a.d
    sound_t, file_t, group_t = (a.ref(a.base + 8 * k) for k in (0, 3, 4))
    sounds, files, groups = a.table(sound_t), a.table(file_t), a.table(group_t)

    like = a.base + sounds[like_sound]
    like_seq = a.base + a.ref(like + 0x18)
    like_file = struct.unpack(">I", d[like + 4:like + 8])[0]
    fileinfo = a.base + files[like_file]
    pos_table = a.base + a.ref(fileinfo + 0x14)
    pos = a.base + a.ref(pos_table + 4)
    group_id = a.u32(pos)
    group = a.base + groups[group_id]
    g_off, g_size = a.u32(group + 0x10), a.u32(group + 0x14)
    items = a.table(a.ref(group + 0x20))

    # The new files' data, each padded to 32 bytes, and where each goes in the group
    blob = bytearray()
    placed = []
    for rseq in rseqs:
        placed.append((g_size + len(blob), len(rseq)))
        blob += rseq
        while len(blob) % 0x20:
            blob += b"\x00"
    insert_at = g_off + g_size

    # New INFO data, appended after the current end of INFO's contents
    extra = bytearray()
    info_end = a.info + a.info_size        # INFO is padded; start the new data there
    def here():
        return info_end + len(extra) - a.base

    new_file_ids, new_sound_ids = [], []
    item_refs, file_refs, sound_refs = [], [], []
    for i, (offset, size) in enumerate(placed):
        file_id = len(files) + i
        new_file_ids.append(file_id)
        item_refs.append(here())
        extra += struct.pack(">IIIIII", file_id, offset, size, 0, 0, 0)
        position = here()
        extra += struct.pack(">II", group_id, len(items) + i)
        positions = here()
        extra += struct.pack(">I", 1) + _ref(position)
        file_refs.append(here())
        extra += struct.pack(">IIi", size, 0, -1) + bytes(8) + _ref(positions)
    for i, file_id in enumerate(new_file_ids):
        seq = here()
        extra += struct.pack(">II", 3, a.u32(like_seq + 4)) + struct.pack(">I", 1) + bytes(d[like_seq + 12:like_seq + 20])
        sound_refs.append(here())
        info = bytearray(d[like:like + 0x2C])
        info[4:8] = struct.pack(">I", file_id)
        info[0x1C:0x20] = struct.pack(">I", seq)
        extra += info
        new_sound_ids.append(len(sounds) + i)

    def copied_table(old_offsets, new_offsets):
        at = here()
        extra.extend(struct.pack(">I", len(old_offsets) + len(new_offsets)))
        for o in old_offsets + new_offsets:
            extra.extend(_ref(o))
        return at
    new_items = copied_table(items, item_refs)
    new_files = copied_table(files, file_refs)
    new_sounds = copied_table(sounds, sound_refs)
    while (len(extra) + a.info_size) % 0x20:
        extra += b"\x00"
    grow = len(extra)

    # Point the tables at their copies; the group gets the new files
    d[a.base + 4:a.base + 8] = struct.pack(">I", new_sounds)
    d[a.base + 0x1C:a.base + 0x20] = struct.pack(">I", new_files)
    d[group + 0x24:group + 0x28] = struct.pack(">I", new_items)
    d[group + 0x14:group + 0x18] = struct.pack(">I", g_size + len(blob))

    # Every group's data moves along by INFO's growth, and the data after the new files by their size too
    for g in groups:
        o = a.base + g
        for field in (0x10, 0x18):
            v = a.u32(o + field)
            if v >= a.file:
                v += grow + (len(blob) if v >= insert_at and not (o == group and field == 0x10) else 0)
            d[o + field:o + field + 4] = struct.pack(">I", v)

    out = bytearray(d[:a.info + a.info_size]) + extra
    file_block = d[a.file:]
    rel = insert_at - a.file
    file_block = file_block[:rel] + blob + file_block[rel:]
    file_block[4:8] = struct.pack(">I", len(file_block))
    out += file_block
    out[a.info + 4:a.info + 8] = struct.pack(">I", a.info_size + grow)
    struct.pack_into(">IIII", out, 0x18, a.info, a.info_size + grow, a.file + grow, len(file_block))
    struct.pack_into(">I", out, 0x08, len(out))
    return bytes(out), new_sound_ids


# ---- The randomizer's sounds ----

# Tatl's sounds (MIDIs of them: assets/sounds, copied into bin/ by tools/build_apworld.py), on bank
# SE6_EVENT's program 9: a looping tone whose two samples (keys up to 90, and 91 up) both sound 7 semitones
# above the key played, so keys move down 7 and each note sounds at its MIDI pitch. The loop holds a note
# for as long as the MIDI says. The new sounds are set up like SEQ_SE6_MAP_WATER_IN1 (sound 873: that bank,
# group GROUP_SE6). The mod plays them by number: the archive has 1377 sounds, so these become 1377 and
# 1378 (mod: tattle_checks.cpp).
TATL_SOUNDS = ["tatl_call.mid", "tatl_tattle.mid"]
TATL_PROGRAM = 9
TATL_TRANSPOSE = -7
TATL_LIKE_SOUND = 873
TATL_VELOCITY = 127   # the notes' loudness (the MIDIs say 100); the sound's own volume is already the most


def add_tatl_sounds(archive: bytes, midi_files: list) -> tuple:
    """The archive with Tatl's sounds added (midi_files: the MIDI files' data, in TATL_SOUNDS order).
    Returns (new archive, their sound numbers)."""
    rseqs = [build_rseq([(start, key, TATL_VELOCITY, length) for start, key, _, length in read_midi(m)],
                        TATL_PROGRAM, TATL_TRANSPOSE)
             for m in midi_files]
    return add_seq_sounds(archive, rseqs, TATL_LIKE_SOUND)
