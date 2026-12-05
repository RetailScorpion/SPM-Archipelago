"""Short-time spectra for loop_finder.py, in pure Python (no numpy on the user's PC).

spectra(mono, rate): every HOP seconds, the song's energy in BANDS log-spaced bands from LOW_HZ to
HIGH_HZ, in dB. The song is first averaged down to RATE (8000 Hz: up to 4 kHz, where voices and most
instruments' character is), then each frame of FRAME samples (128 ms) gets a Hann window and an FFT.
"""

import cmath
import math

RATE = 8000
FRAME = 1024
HOP = 0.05
BANDS = 24
LOW_HZ = 100.0
HIGH_HZ = 3800.0


def _fft_plan(n: int):
    """Bit-reversed order and twiddle factors for an n-point FFT (n a power of 2)."""
    bits = n.bit_length() - 1
    order = [int(format(i, f"0{bits}b")[::-1], 2) for i in range(n)]
    twiddles = [cmath.exp(-2j * math.pi * k / n) for k in range(n // 2)]
    return order, twiddles


def _fft(x: list, order: list, twiddles: list) -> list:
    """In-order radix-2 FFT of a list of n numbers."""
    n = len(x)
    a = [x[i] for i in order]
    size = 2
    while size <= n:
        half = size // 2
        step = n // size
        for start in range(0, n, size):
            k = 0
            for j in range(start, start + half):
                t = twiddles[k] * a[j + half]
                u = a[j]
                a[j] = u + t
                a[j + half] = u - t
                k += step
        size *= 2
    return a


def _band_edges() -> list:
    """The FFT bins where each band starts (and the last one ends)."""
    edges = []
    for b in range(BANDS + 1):
        hz = LOW_HZ * (HIGH_HZ / LOW_HZ) ** (b / BANDS)
        edges.append(max(1, int(round(hz * FRAME / RATE))))
    for b in range(1, len(edges)):
        edges[b] = max(edges[b], edges[b - 1] + 1)  # every band at least one bin
    return edges


def hop_samples(rate: int) -> int:
    """How many of the song's own samples one step of spectra() is."""
    factor = max(1, rate // RATE)
    return int(rate / factor * HOP) * factor


def spectra(mono: list, rate: int) -> list:
    """[[dB per band] every HOP seconds] (step i starts at sample i * hop_samples(rate))."""
    factor = max(1, rate // RATE)
    low = [sum(mono[i:i + factor]) / factor for i in range(0, len(mono) - factor + 1, factor)]
    real_rate = rate / factor
    hop = int(real_rate * HOP)
    window = [0.5 - 0.5 * math.cos(2 * math.pi * i / FRAME) for i in range(FRAME)]
    order, twiddles = _fft_plan(FRAME)
    edges = _band_edges()
    out = []
    for start in range(0, len(low) - FRAME + 1, hop):
        frame = low[start:start + FRAME]
        spec = _fft([frame[i] * window[i] for i in range(FRAME)], order, twiddles)
        power = [abs(c) ** 2 for c in spec[:FRAME // 2]]
        out.append([10 * math.log10(sum(power[edges[b]:edges[b + 1]]) / (edges[b + 1] - edges[b]) + 1.0)
                    for b in range(BANDS)])
    return out
