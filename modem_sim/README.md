# LoRa modem simulation worksheet

You write the code. Goal: build LoRa's modulation on the PC, push it through noise, and compare the
simulated limit with the datasheet and with your measurements. It shows that you understand why
LoRa works below the noise floor, not only that it does.

`modem.py` has empty functions for stages 1 to 4. `python selfcheck.py` compares them with known answers.
Set-up: `python -m pip install numpy matplotlib`

Everything works at one sample per chip: sampling rate = bandwidth, so one symbol is N = 2^SF samples.

## Stage 1. One symbol (`chirp`)

**What.** A LoRa symbol is a tone whose frequency rises linearly across the whole bandwidth during one
symbol and wraps around at the top. The symbol value s (0 to N-1) is the frequency it starts at.
**Formula.** For sample n = 0 to N-1, in units of the sampling rate:

- frequency at sample n: f(n) = s/N - 1/2 + n/N (wrapping happens by itself at this sampling rate)
- phase: phi(n) = 2 pi ( n^2 / (2N) + (s/N - 1/2) n )
- sample: x(n) = exp(j phi(n))

Symbol 0 is the plain up-chirp from -BW/2 to +BW/2.
**Check.** Every sample has magnitude 1. `selfcheck.py` also checks the slope and the start frequency.

## Stage 2. Demodulate (`demodulate`)

**What.** Multiply the received symbol by the complex conjugate of symbol 0 ("de-chirp"). What is left
is a constant tone at frequency s/N. Take the FFT: the bin with the largest magnitude is s.
**Why it matters.** The FFT adds the N samples of the tone in phase, while noise adds at random. The
peak grows like N, the noise like sqrt(N): that is the processing gain, and it doubles with every SF step.
**Check.** Without noise every symbol comes back, and the peak has height N (128 at SF7).

## Stage 3. Noise (`add_noise`)

**What.** Complex white Gaussian noise with total power 10^(-SNR/10), half in the real and half in the
imaginary part. The signal has power 1, and the sampling rate equals the bandwidth, so this SNR is the
same quantity the radio reports (signal against noise within the bandwidth).
**Check.** At -10 dB the noise power is 10.

## Stage 4. Symbol error rate (`symbol_error_rate`)

**What.** Send many random symbols through noise and count how often the demodulator picks a wrong bin.
**Check.** SF7: about 0.20 at -12 dB, 0.038 at -10 dB, 0.0016 at -8 dB. SF9: about 0.077 at -16 dB.

## Stage 5. The waterfall plot (your own code from here)

Symbol error rate against SNR from -26 to -4 dB, one curve per SF from 7 to 12, logarithmic vertical axis.
Use enough symbols per point that the low end is meaningful (to see 0.001 you need many thousands).

Questions to answer in the talk:

1. How far apart are neighbouring curves? (Theory and a correct simulation give about 2.7 dB.)
2. Where does each curve cross 1 %? (About -9.0, -11.7, -14.5, -17.2, -20.0, -22.8 dB for SF7 to SF12.)
3. Semtech's limits are -7.5 to -20 dB. Why is a real receiver 1.5 to 3 dB worse than your simulation?
   (Think of what the simulation leaves out: finding the preamble, frequency and timing offsets, a whole
   packet of symbols that must all be right, the receiver's own noise.)

## Stage 6. Simulation against measurement

Put your measured delivery ratio against measured SNR (from the sweep at the weakest spot) on the same
axes as a packet-level prediction from stage 5. A first estimate without error correction: a packet
of M symbols survives with probability (1 - SER)^M. Where do the curves agree, where not, and why?
Remember the survivor bias from analysis stage 4.

## Stage 7. Pictures that explain (optional)

- Spectrogram of a short packet: 8 up-chirps of preamble, 2 sync symbols, 2.25 down-chirps, then data symbols.
  Use a higher sampling rate (4 samples per chip) so the picture is smooth.
- The FFT output of one symbol at +10 dB, -10 dB and -20 dB: the peak sinking into the noise.

## Stage 8. Two packets at once (optional, links to the collision experiment)

Add a second chirp with a different symbol value and a chosen power difference, then demodulate.

- Same SF: at which power difference does the wanted symbol win reliably?
- Different SF: de-chirping with the wrong slope leaves the interferer spread across all bins. Show it.

Compare with the delivery of "hit" packets you measured.
