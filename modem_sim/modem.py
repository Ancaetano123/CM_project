"""A LoRa modem on the PC: make the chirps, add noise, demodulate. THE FUNCTION BODIES ARE YOURS TO WRITE.

README.md in this folder explains every stage. Run  python selfcheck.py  after each one.
Everything here works at one sample per chip: the sampling rate equals the bandwidth, so one
symbol of spreading factor SF is N = 2**SF complex samples.

Written by: (your names)
"""
import numpy as np


def chirp(sf, symbol):
    """The N = 2**sf complex samples of one LoRa symbol with value `symbol` (0 to N-1). README stage 1.

    Every sample has magnitude 1.
    """
    raise NotImplementedError("stage 1: write chirp")


def demodulate(sf, samples):
    """The symbol value (0 to N-1) carried by the N samples of one received symbol. README stage 2."""
    raise NotImplementedError("stage 2: write demodulate")


def add_noise(samples, snr_db, rng):
    """The samples plus complex white Gaussian noise at the given signal-to-noise ratio. README stage 3.

    The signal has power 1 (magnitude 1), so the noise power is 10 ** (-snr_db / 10),
    split equally between the real and the imaginary part.
    rng is a numpy random generator: np.random.default_rng(seed).
    """
    raise NotImplementedError("stage 3: write add_noise")


def symbol_error_rate(sf, snr_db, n_symbols, rng):
    """Share of wrongly demodulated symbols among n_symbols random symbols sent through noise. README stage 4."""
    raise NotImplementedError("stage 4: write symbol_error_rate")
