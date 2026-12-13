import glob
import math
import os

import numpy as np
import pandas as pd
from scipy import stats


def toa_ms(sf, bw_hz, cr, payload_len, preamble=8):
    """Time on air of one LoRa packet in milliseconds (README stage 1).

    sf           spreading factor, 7 to 12
    bw_hz        bandwidth in Hz, for example 125000
    cr           coding rate as the denominator: 5 means 4/5, 8 means 4/8
    payload_len  number of payload bytes
    preamble     number of preamble symbols the transmitter was set to

    The firmware always uses: explicit header, CRC on, low data rate optimisation when one symbol
    lasts 16 ms or longer.
    """
    # 1. How long one symbol lasts. A symbol has 2^SF possible values and the radio sends
    #    BW chips per second, so one symbol takes 2^SF / BW seconds. We keep milliseconds.
    ts_ms = 1000.0 * (2 ** sf) / bw_hz

    # 2. Low data rate optimisation: switched on for long symbols (16 ms or more).
    de = 1 if ts_ms >= 16.0 else 0

    # 3. Number of symbols that carry the payload.
    #    8*PL        payload bits
    #    +16         checksum (CRC) bits
    #    -4*SF + 8   the first symbols are already used by the header (formula from the datasheet)
    #    +20         explicit header bits
    bits = 8 * payload_len + 16 - 4 * sf + 8 + 20
    blocks = math.ceil(max(bits, 0) / (4 * (sf - 2 * de)))   # groups of symbols, always rounded up
    payload_symbols = blocks * cr                            # each group is sent with CR symbols

    # 4. Preamble (+4.25 for the sync word) + 8 header symbols + payload symbols, times Ts.
    return (preamble + 4.25 + 8 + payload_symbols) * ts_ms


def wilson_interval(k, n, conf=0.95):
    """Confidence interval for a proportion (README stage 3).

    k packets out of n were received. Returns (low, high), both between 0 and 1.
    """
    if n <= 0:
        return (0.0, 1.0)            # nothing was sent: we know nothing, so the whole range

    z = stats.norm.ppf(0.5 + conf / 2)    # 1.96 for 95 %
    p = k / n

    centre = (p + z ** 2 / (2 * n)) / (1 + z ** 2 / n)
    half = z * math.sqrt(p * (1 - p) / n + z ** 2 / (4 * n ** 2)) / (1 + z ** 2 / n)

    # min/max only remove tiny rounding errors such as 1.0000000000000002
    return (max(0.0, centre - half), min(1.0, centre + half))


def mean_ci(values, conf=0.95):
    """Mean of a list of numbers and the half-width of its confidence interval (README stage 4).

    Returns (mean, half_width), so the interval is mean - half_width to mean + half_width.
    Use the Student t distribution (the sample is small and its spread is estimated from itself).
    """
    x = np.asarray(list(values), dtype=float)
    n = len(x)
    if n == 0:
        return (float("nan"), float("nan"))
    mean = x.mean()
    if n == 1:
        return (mean, float("nan"))   # one number has no spread, so no interval

    s = x.std(ddof=1)                          # sample standard deviation: divide by n - 1
    t = stats.t.ppf(0.5 + conf / 2, n - 1)     # Student quantile, n - 1 degrees of freedom
    return (mean, t * s / math.sqrt(n))


def load_folder(folder):
    """Read one log folder written by tools/station.py (README stage 2).

    Returns a dict with one pandas DataFrame per CSV file that exists in the folder,
    keyed by the file name without ".csv":  {"RX": ..., "TX": ..., "SLOT": ..., ...}
    """
    tables = {}
    for path in sorted(glob.glob(os.path.join(folder, "*.csv"))):
        name = os.path.splitext(os.path.basename(path))[0]    # ".../RX.csv" -> "RX"
        df = pd.read_csv(path)
        if "pc_time" in df.columns:                           # turn the text into real timestamps
            df["pc_time"] = pd.to_datetime(df["pc_time"])
        tables[name] = df
    return tables


def delivery_table(slot, skip=None):
    """Delivery ratio of every setting of a sweep, seen by the RECEIVER (README stage 3).

    slot  the SLOT DataFrame of the receiving board (may hold several runs)
    skip  optional list of (run, slot) pairs to leave out, for example slots of a stopped run

    Returns a DataFrame with one row per SLOT line whose role is "rx" and these columns:
      run, slot, sf, bw_hz, cr, pwr_dbm, len, n, ok, pdr, pdr_low, pdr_high
    pdr is ok / n. pdr_low and pdr_high are the 95 % Wilson interval.
    (crc_fail is added at the end: packets that were detected but damaged.)
    """
    rx = slot[slot["role"] == "rx"].copy()

    if skip:
        drop = rx.apply(lambda r: (r["run"], r["slot"]) in set(skip), axis=1)
        rx = rx[~drop]

    rx["pdr"] = rx["ok"] / rx["n"]
    bounds = [wilson_interval(k, n) for k, n in zip(rx["ok"], rx["n"])]
    rx["pdr_low"] = [b[0] for b in bounds]
    rx["pdr_high"] = [b[1] for b in bounds]

    cols = ["run", "slot", "sf", "bw_hz", "cr", "pwr_dbm", "len", "n", "ok",
            "pdr", "pdr_low", "pdr_high", "crc_fail"]
    return rx[cols].reset_index(drop=True)
