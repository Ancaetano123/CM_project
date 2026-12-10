"""Checks your analysis.py against known answers.   python selfcheck.py

The log-file checks use the folder ../sample_data. That data is SIMULATED (see its README): it
exists so you can test your code before you have measurements. Never show it as a result.
"""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SAMPLE = os.path.join(HERE, "..", "sample_data", "sweep_node2_receiver")
passed = failed = waiting = 0


def check(name, fn):
    global passed, failed, waiting
    try:
        problem = fn()
    except NotImplementedError as e:
        waiting += 1
        print(f"  to do   {name}  ({e})")
        return
    except Exception as e:                      # your code raised something else
        failed += 1
        print(f"  ERROR   {name}: {type(e).__name__}: {e}")
        return
    if problem:
        failed += 1
        print(f"  WRONG   {name}: {problem}")
    else:
        passed += 1
        print(f"  ok      {name}")


def close(got, want, tol):
    return abs(float(got) - want) <= tol


import analysis as a


def t_toa():
    cases = [((7, 125000, 5, 20), 56.576), ((9, 125000, 5, 20), 185.344), ((12, 125000, 5, 20), 1318.912),
             ((11, 250000, 5, 20), 329.728), ((12, 250000, 5, 20), 659.456), ((10, 125000, 8, 20), 493.568),
             ((7, 125000, 5, 12), 41.216), ((8, 250000, 6, 51), 106.752), ((7, 500000, 5, 255), 99.904)]
    for args, want in cases:
        got = a.toa_ms(*args)
        if not close(got, want, 0.002):
            return f"toa_ms{args} gave {got}, expected {want} ms"


def t_wilson():
    cases = [((13, 40), (0.2008, 0.4798)), ((0, 40), (0.0, 0.0876)), ((40, 40), (0.9124, 1.0)),
             ((36, 40), (0.7695, 0.9604)), ((1, 2), (0.0945, 0.9055))]
    for args, want in cases:
        lo, hi = a.wilson_interval(*args)
        if not (close(lo, want[0], 0.0006) and close(hi, want[1], 0.0006)):
            return f"wilson_interval{args} gave ({lo:.4f}, {hi:.4f}), expected {want}"
    lo, hi = a.wilson_interval(13, 40, conf=0.99)
    if not (close(lo, 0.1715, 0.0006) and close(hi, 0.5283, 0.0006)):
        return f"with conf=0.99, 13 of 40 gave ({lo:.4f}, {hi:.4f}), expected (0.1715, 0.5283)"


def t_mean_ci():
    m, h = a.mean_ci([1, 2, 3, 4, 10])
    if not (close(m, 4.0, 1e-9) and close(h, 4.3899, 0.0006)):
        return f"mean_ci([1,2,3,4,10]) gave ({m}, {h:.4f}), expected (4.0, 4.3899)"
    m, h = a.mean_ci([1, 2, 3, 4, 10], conf=0.90)
    if not close(h, 3.3707, 0.0006):
        return f"with conf=0.90 the half-width is {h:.4f}, expected 3.3707"


def t_load():
    d = a.load_folder(SAMPLE)
    for key in ("RX", "SLOT", "RUN"):
        if key not in d:
            return f'"{key}" is missing from the result (the folder has {key}.csv)'
    if len(d["RX"]) != 691 or len(d["SLOT"]) != 23:
        return f'RX has {len(d["RX"])} rows and SLOT {len(d["SLOT"])}; expected 691 and 23'


def t_delivery():
    d = a.load_folder(SAMPLE)
    t = a.delivery_table(d["SLOT"])
    for col in ("run", "slot", "sf", "bw_hz", "cr", "pwr_dbm", "len", "n", "ok", "pdr", "pdr_low", "pdr_high"):
        if col not in t.columns:
            return f'column "{col}" is missing'
    if len(t) != 20:
        return f"{len(t)} rows; expected 20 (12 of run 4609 and 8 of run 4611; the ping run has no rx rows)"
    want = {(4609, 7, 125000): (0.325, 0.2008, 0.4798), (4609, 9, 125000): (0.900, 0.7695, 0.9604),
            (4609, 12, 125000): (1.0, 0.9124, 1.0), (4609, 7, 250000): (0.025, 0.0044, 0.1288),
            (4609, 9, 250000): (0.600, 0.4460, 0.7365)}
    for (run, sf, bw), (pdr, lo, hi) in want.items():
        row = t[(t.run == run) & (t.sf == sf) & (t.bw_hz == bw)]
        if len(row) != 1:
            return f"expected exactly one row for run {run}, SF{sf}, {bw} Hz"
        r = row.iloc[0]
        if not (close(r.pdr, pdr, 1e-6) and close(r.pdr_low, lo, 0.0006) and close(r.pdr_high, hi, 0.0006)):
            return (f"run {run} SF{sf} {bw} Hz: got pdr {r.pdr:.3f} ({r.pdr_low:.4f} to {r.pdr_high:.4f}), "
                    f"expected {pdr:.3f} ({lo:.4f} to {hi:.4f})")


def t_signal():
    d = a.load_folder(SAMPLE)
    rx = d["RX"]
    good = rx[(rx.run == 4609) & (rx.sf == 10) & (rx.bw_hz == 125000) & (rx.crc_ok == 1) & (rx.type == "data")]
    if len(good) != 40:
        return f"your RX table gives {len(good)} good SF10/125 kHz packets in run 4609; expected 40"
    m, h = a.mean_ci(good.snr_db)
    if not (close(m, -9.713, 0.002) and close(h, 0.601, 0.002)):
        return f"mean SNR of those packets: got {m:.3f} +- {h:.3f} dB, expected -9.713 +- 0.601 dB"


print("Self-check of analysis.py")
check("stage 1  time on air", t_toa)
check("stage 2  load a log folder", t_load)
check("stage 3  Wilson interval", t_wilson)
check("stage 3  delivery table", t_delivery)
check("stage 4  mean and confidence interval", t_mean_ci)
check("stage 4  mean SNR of one setting", t_signal)
print(f"\n{passed} ok, {failed} wrong, {waiting} still to write")
sys.exit(1 if failed else 0)
