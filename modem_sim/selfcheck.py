"""Checks your modem.py against known answers.   python selfcheck.py   (takes about a minute)"""
import sys

import numpy as np

passed = failed = waiting = 0


def check(name, fn):
    global passed, failed, waiting
    try:
        problem = fn()
    except NotImplementedError as e:
        waiting += 1
        print(f"  to do   {name}  ({e})")
        return
    except Exception as e:
        failed += 1
        print(f"  ERROR   {name}: {type(e).__name__}: {e}")
        return
    if problem:
        failed += 1
        print(f"  WRONG   {name}: {problem}")
    else:
        passed += 1
        print(f"  ok      {name}")


import modem as m


def t_chirp():
    for sf in (7, 10):
        x = np.asarray(m.chirp(sf, 37))
        if x.shape != (2 ** sf,):
            return f"chirp({sf}, 37) has shape {x.shape}; expected ({2 ** sf},)"
        if not np.iscomplexobj(x):
            return "the samples must be complex numbers"
        if not np.allclose(np.abs(x), 1.0, atol=1e-9):
            return "every sample must have magnitude 1"
    # the frequency must rise by the same amount from each sample to the next (a chirp),
    # and symbol 0 must start at the lowest frequency of the band, -BW/2
    x = np.asarray(m.chirp(7, 0))
    step = np.angle(x[1:] * np.conj(x[:-1]))                 # phase step = 2 pi f / fs
    rise = np.angle(np.exp(1j * (step[1:] - step[:-1])))
    if not np.allclose(rise, 2 * np.pi / 128, atol=1e-6):
        return "the frequency of symbol 0 must rise by BW/N per sample (phase step grows by 2*pi/N each sample)"
    if abs(abs(step[0]) - np.pi) > 2 * np.pi / 128:
        return "symbol 0 must start at the lower band edge (first phase step close to -pi)"


def t_roundtrip():
    for sf in (7, 9):
        for s in range(2 ** sf):
            got = m.demodulate(sf, m.chirp(sf, s))
            if got != s:
                return f"SF{sf}: sent symbol {s}, demodulated {got}"


def t_noise():
    rng = np.random.default_rng(3)
    clean = np.asarray(m.chirp(12, 5))
    for snr in (0.0, -10.0):
        noisy = np.asarray(m.add_noise(clean, snr, rng))
        noise = noisy - clean
        power = np.mean(np.abs(noise) ** 2)
        want = 10 ** (-snr / 10)
        if abs(power / want - 1) > 0.08:
            return f"at {snr} dB the noise power is {power:.3f}; expected about {want:.3f}"
        if abs(np.mean(noise.real ** 2) / np.mean(noise.imag ** 2) - 1) > 0.15:
            return "the real and the imaginary part of the noise must have the same power"


def t_ser():
    rng = np.random.default_rng(1)
    # (sf, snr, symbols, lowest and highest acceptable result); theory: 0.203, 0.038, 0.077
    for sf, snr, n, lo, hi in [(7, -12, 20000, 0.189, 0.217), (7, -10, 20000, 0.031, 0.045), (9, -16, 5000, 0.058, 0.096)]:
        ser = m.symbol_error_rate(sf, snr, n, rng)
        if not lo <= ser <= hi:
            return f"SF{sf} at {snr} dB: symbol error rate {ser:.4f}; expected between {lo} and {hi}"
    if m.symbol_error_rate(7, 10, 2000, rng) != 0:
        return "at +10 dB there must be no symbol errors at all"


print("Self-check of modem.py")
check("stage 1  chirp", t_chirp)
check("stage 2  demodulate (no noise)", t_roundtrip)
check("stage 3  noise", t_noise)
check("stage 4  symbol error rate", t_ser)
print(f"\n{passed} ok, {failed} wrong, {waiting} still to write")
sys.exit(1 if failed else 0)
