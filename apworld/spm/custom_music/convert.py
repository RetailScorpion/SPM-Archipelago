"""Converting songs for Super Paper Mario's Music shuffle: MP3s (or any song Windows can play: M4A,
WAV, WMA, FLAC...) into BRSTM files laid out like the game's own (custom_music/app.py is the window).

Each song:
  - is read with Windows' own decoder (Media Foundation, through ctypes: nothing to install)
  - is made stereo (a mono song is copied to both sides; more than 2 channels keep the first two)
  - is resampled to 32000 Hz (by Windows), and marked in the file as 64000 Hz: the game plays every
    song at half speed, so the Fast Flower can play it at the file's speed (and the Slow Flower
    slower still). Its own songs are stored double speed, at 44100 Hz, so they sound like 22050 Hz
    ones; 32000 played as 64000 halved sounds better and still fits the file's 16-bit rate field
    (a custom song at 44100 played at half speed: user, 2026-11-25)
  - keeps its own volume (user, 2026-12-03: levelling every song to the game's average, -13 dBFS,
    left many of them "really quiet")
  - gets loop points from the music itself (loop_finder.py)
and is written to <folder>/<its name>.brstm (brstm.py). Encoding is pure Python, so slow: about a
minute for a 3-minute song, with SONGS_AT_ONCE songs at a time.

A fanfare (user, 2026-12-01) is converted the same way, but plays once: no loop points, its silence at
the end cut off, the file's "loop" setting off. It's kept whole, however long (the user's choice).

progress(path, at, to, seconds), if given, is told as each step starts: the song is `at` (0 to 1) of
the way through, and the step should bring it to `to` in about `seconds` (the window's progress bar
moves along meanwhile).
"""

import ctypes
import os
import sys
from array import array
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from ctypes import POINTER, byref, c_int64, c_uint32, c_ulong, c_void_p, wintypes

from . import brstm, loop_finder

SONG_RATE = 32000     # the rate the song really is, once converted
GAME_SPEED_UP = 2     # what the file says: the game plays songs at half the file's rate
# Songs converted at the same time, and the processes encoding their channels (2 per song). A
# 5-minute song takes about 1 GB while it's prepared.
SONGS_AT_ONCE = 4
ENCODERS = SONGS_AT_ONCE * 2
SONG_TYPES = [("Songs", "*.mp3 *.m4a *.aac *.wav *.wma *.flac *.ogg"), ("All files", "*.*")]


# ---- Reading a song with Media Foundation ----

class GUID(ctypes.Structure):
    _fields_ = [("Data1", c_ulong), ("Data2", wintypes.WORD), ("Data3", wintypes.WORD), ("Data4", ctypes.c_ubyte * 8)]

    def __init__(self, text: str):
        super().__init__()
        h = text.replace("-", "")
        self.Data1 = int(h[0:8], 16)
        self.Data2 = int(h[8:12], 16)
        self.Data3 = int(h[12:16], 16)
        for i in range(8):
            self.Data4[i] = int(h[16 + 2 * i:18 + 2 * i], 16)


MF_MT_MAJOR_TYPE = GUID("48eba18e-f8c9-4687-bf11-0a74c9f96a8f")
MF_MT_SUBTYPE = GUID("f7e34c9a-42e8-4714-b74b-cb29d72c35e5")
MF_MT_AUDIO_NUM_CHANNELS = GUID("37e48bf5-645e-4c5b-89de-ada9e29b696a")
MF_MT_AUDIO_SAMPLES_PER_SECOND = GUID("5faeeae7-0290-4c31-9e8a-c534f68d9dba")
MF_MT_AUDIO_BITS_PER_SAMPLE = GUID("f2deb57f-40fa-4764-aa33-ed4f2d1ff669")
MFMediaType_Audio = GUID("73647561-0000-0010-8000-00aa00389b71")
MFAudioFormat_PCM = GUID("00000001-0000-0010-8000-00aa00389b71")
MF_VERSION = 0x00020070
FIRST_AUDIO_STREAM = 0xFFFFFFFD
END_OF_STREAM = 0x2

# Method numbers in each interface's table (IUnknown's 3 come first)
READER_SET_CURRENT_TYPE = 7
READER_GET_CURRENT_TYPE = 6
READER_READ_SAMPLE = 9
ATTR_GET_UINT32 = 7
ATTR_SET_UINT32 = 21
ATTR_SET_GUID = 24
SAMPLE_TO_CONTIGUOUS = 41
BUFFER_LOCK = 3
BUFFER_UNLOCK = 4
RELEASE = 2


def _call(obj, index: int, *args, argtypes=()):
    """Calls method `index` of a COM object; raises on a failure code."""
    table = ctypes.cast(obj, POINTER(POINTER(c_void_p)))[0]
    fn = ctypes.WINFUNCTYPE(ctypes.HRESULT, c_void_p, *argtypes)(table[index])
    return fn(obj, *args)


def _release(obj):
    if obj:
        table = ctypes.cast(obj, POINTER(POINTER(c_void_p)))[0]
        ctypes.WINFUNCTYPE(c_ulong, c_void_p)(table[RELEASE])(obj)


def read_song(path: str, rate: int = 0) -> tuple:
    """(rate, channels, interleaved 16-bit samples) of any song Windows can play. With a rate, Windows
    is asked for stereo at that rate (if it can't, the song comes as it is)."""
    ole32 = ctypes.windll.ole32
    mfplat = ctypes.windll.mfplat
    mfreadwrite = ctypes.windll.mfreadwrite
    ole32.CoInitializeEx(None, 0)
    mfplat.MFStartup(MF_VERSION, 0)
    reader = c_void_p()
    hr = mfreadwrite.MFCreateSourceReaderFromURL(ctypes.c_wchar_p(os.path.abspath(path)), None, byref(reader))
    if hr != 0:
        raise OSError(f"Windows couldn't open it as a song (error {hr & 0xFFFFFFFF:#x})")
    try:
        want = c_void_p()
        mfplat.MFCreateMediaType(byref(want))
        _call(want, ATTR_SET_GUID, byref(MF_MT_MAJOR_TYPE), byref(MFMediaType_Audio), argtypes=(c_void_p, c_void_p))
        _call(want, ATTR_SET_GUID, byref(MF_MT_SUBTYPE), byref(MFAudioFormat_PCM), argtypes=(c_void_p, c_void_p))
        _call(want, ATTR_SET_UINT32, byref(MF_MT_AUDIO_BITS_PER_SAMPLE), 16, argtypes=(c_void_p, c_uint32))
        if rate:
            _call(want, ATTR_SET_UINT32, byref(MF_MT_AUDIO_SAMPLES_PER_SECOND), rate, argtypes=(c_void_p, c_uint32))
            _call(want, ATTR_SET_UINT32, byref(MF_MT_AUDIO_NUM_CHANNELS), 2, argtypes=(c_void_p, c_uint32))
        try:
            _call(reader, READER_SET_CURRENT_TYPE, FIRST_AUDIO_STREAM, None, want, argtypes=(c_uint32, c_void_p, c_void_p))
        except OSError:
            if not rate:
                raise
            _release(want)
            _release(reader)
            reader = None
            return read_song(path)
        _release(want)
        got = c_void_p()
        _call(reader, READER_GET_CURRENT_TYPE, FIRST_AUDIO_STREAM, byref(got), argtypes=(c_uint32, c_void_p))
        channels, rate, bits = c_uint32(), c_uint32(), c_uint32()
        _call(got, ATTR_GET_UINT32, byref(MF_MT_AUDIO_NUM_CHANNELS), byref(channels), argtypes=(c_void_p, c_void_p))
        _call(got, ATTR_GET_UINT32, byref(MF_MT_AUDIO_SAMPLES_PER_SECOND), byref(rate), argtypes=(c_void_p, c_void_p))
        _call(got, ATTR_GET_UINT32, byref(MF_MT_AUDIO_BITS_PER_SAMPLE), byref(bits), argtypes=(c_void_p, c_void_p))
        _release(got)
        if bits.value != 16:
            raise OSError(f"Windows gave {bits.value}-bit samples, not 16")
        pcm = bytearray()
        while True:
            index, flags, stamp, sample = c_uint32(), c_uint32(), c_int64(), c_void_p()
            _call(reader, READER_READ_SAMPLE, FIRST_AUDIO_STREAM, 0, byref(index), byref(flags), byref(stamp), byref(sample),
                  argtypes=(c_uint32, c_uint32, c_void_p, c_void_p, c_void_p, c_void_p))
            if sample:
                buffer = c_void_p()
                _call(sample, SAMPLE_TO_CONTIGUOUS, byref(buffer), argtypes=(c_void_p,))
                data, size = c_void_p(), c_uint32()
                _call(buffer, BUFFER_LOCK, byref(data), None, byref(size), argtypes=(c_void_p, c_void_p, c_void_p))
                pcm += ctypes.string_at(data, size.value)
                _call(buffer, BUFFER_UNLOCK)
                _release(buffer)
                _release(sample)
            if flags.value & END_OF_STREAM:
                break
    finally:
        _release(reader)
    samples = array("h")
    samples.frombytes(bytes(pcm[:len(pcm) - len(pcm) % 2]))
    if sys.byteorder != "little":
        samples.byteswap()
    return rate.value, channels.value, samples


# ---- Making it fit the game ----

def to_stereo(channels: int, samples: array) -> list:
    """[left, right] lists of samples."""
    if channels == 1:
        mono = samples.tolist()
        return [mono, list(mono)]
    return [samples[0::channels].tolist(), samples[1::channels].tolist()]


def resample(x: list, rate: int, new_rate: int) -> list:
    """Linear resampling (only if Windows couldn't resample the song itself)."""
    count = int(len(x) * new_rate / rate)
    step = rate / new_rate
    out = []
    for i in range(count):
        pos = i * step
        j = int(pos)
        frac = pos - j
        a = x[j]
        b = x[j + 1] if j + 1 < len(x) else a
        out.append(int(round(a + (b - a) * frac)))
    return out


def safe_name(path: str) -> str:
    stem = os.path.splitext(os.path.basename(path))[0]
    keep = "".join(ch if ch.isalnum() or ch in " -_()'&!." else "_" for ch in stem).strip(" .")
    return keep or "song"


# How far through a song each step takes it (for the progress bar), and how long the steps take for
# each second of the song (measured: 4 songs at once, 8 encoding processes)
READ_DONE = 0.05
LOOP_DONE = 0.25
READ_SECONDS = 3.0
LOOP_PER_SECOND = 0.05
ENCODE_PER_SECOND = 1 / 3


def _no_progress(path, at, to, seconds):
    pass


def convert(path: str, out_dir: str, pool: ProcessPoolExecutor, say=print, fanfare: bool = False,
            progress=_no_progress) -> str:
    """Converts one song (or, with fanfare, a play-once jingle) into out_dir; returns the new file's path."""
    say(f"Reading {os.path.basename(path)}...")
    progress(path, 0.0, READ_DONE, READ_SECONDS)
    rate, channels, samples = read_song(path, SONG_RATE)
    left, right = to_stereo(channels, samples)
    if rate != SONG_RATE:
        say(f"  {rate} Hz: resampling to {SONG_RATE}")
        left, right = resample(left, rate, SONG_RATE), resample(right, rate, SONG_RATE)
        rate = SONG_RATE
    if len(left) < brstm.SAMPLES_PER_FRAME:
        raise ValueError("it's empty")
    if fanfare:
        end = loop_finder._trimmed_end([(p + q) >> 1 for p, q in zip(left, right)])
        left, right = left[:end], right[:end]
        loop_start, encode_from = 0, READ_DONE
    else:
        say("  Finding loop points...")
        progress(path, READ_DONE, LOOP_DONE, len(left) / rate * LOOP_PER_SECOND)
        start, end, text = loop_finder.find_loop(left, right, rate)
        say(f"  {os.path.basename(path)}: {text}")
        (left, right), loop_start = loop_finder.apply_loop([left, right], start, end, rate, brstm.SAMPLES_PER_BLOCK)
        encode_from = LOOP_DONE
    total = len(left)
    if total < brstm.SAMPLES_PER_FRAME:
        raise ValueError("it's silent")
    say(f"  {total / rate:.0f} seconds at {rate} Hz: encoding (about {total / rate * ENCODE_PER_SECOND:.0f} s)...")
    progress(path, encode_from, 1.0, total / rate * ENCODE_PER_SECOND)
    # (as 16-bit arrays: far smaller to hand to the encoding processes than lists)
    padded = [array("h", c + [0] * (-total % brstm.SAMPLES_PER_FRAME)) for c in (left, right)]
    del left, right
    encoded = list(pool.map(brstm.encode_channel, padded))
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, safe_name(path) + ".brstm")
    with open(out, "wb") as f:
        f.write(brstm.assemble(encoded, total, rate * GAME_SPEED_UP, loop_start, loop=not fanfare))
    say(f"  Saved {os.path.basename(out)}")
    return out


def convert_all(paths: list, out_dir: str, pool: ProcessPoolExecutor, say=print, fanfare: bool = False,
                progress=_no_progress) -> int:
    """Converts songs (or fanfares), SONGS_AT_ONCE at a time; a song that fails is reported and skipped.
    Returns how many were converted. Each song's progress ends at 1 (0 seconds), failed or not."""
    def one(path):
        try:
            convert(path, out_dir, pool, say, fanfare, progress)
            return 1
        except Exception as error:  # one bad file shouldn't stop the rest
            say(f"  Couldn't convert {os.path.basename(path)}: {error}")
            return 0
        finally:
            progress(path, 1.0, 1.0, 0.0)
    with ThreadPoolExecutor(max_workers=SONGS_AT_ONCE) as songs:
        return sum(songs.map(one, paths))
