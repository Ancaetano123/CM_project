"""Analysis of the LoRa test bench logs. THE FUNCTION BODIES ARE YOURS TO WRITE.

Each function below has a description of what goes in and what must come out, and nothing else.
README.md in this folder explains every stage (what it is for, the formula, how to check it).
Run  python selfcheck.py  after each stage: it compares your results with known answers.

Written by: (your names)
"""
import math

import numpy as np
import pandas as pd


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
    raise NotImplementedError("stage 1: write toa_ms")


def wilson_interval(k, n, conf=0.95):
    """Confidence interval for a proportion (README stage 3).

    k packets out of n were received. Returns (low, high), both between 0 and 1.
    """
    raise NotImplementedError("stage 3: write wilson_interval")


def mean_ci(values, conf=0.95):
    """Mean of a list of numbers and the half-width of its confidence interval (README stage 4).

    Returns (mean, half_width), so the interval is mean - half_width to mean + half_width.
    Use the Student t distribution (the sample is small and its spread is estimated from itself).
    """
    raise NotImplementedError("stage 4: write mean_ci")


def load_folder(folder):
    """Read one log folder written by tools/station.py (README stage 2).

    Returns a dict with one pandas DataFrame per CSV file that exists in the folder,
    keyed by the file name without ".csv":  {"RX": ..., "TX": ..., "SLOT": ..., ...}
    """
    raise NotImplementedError("stage 2: write load_folder")


def delivery_table(slot):
    """Delivery ratio of every setting of a sweep, seen by the RECEIVER (README stage 3).

    slot  the SLOT DataFrame of the receiving board (may hold several runs)

    Returns a DataFrame with one row per SLOT line whose role is "rx" and these columns:
      run, slot, sf, bw_hz, cr, pwr_dbm, len, n, ok, pdr, pdr_low, pdr_high
    pdr is ok / n. pdr_low and pdr_high are the 95 % Wilson interval.
    """
    raise NotImplementedError("stage 3: write delivery_table")
