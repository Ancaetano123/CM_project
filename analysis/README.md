# Analysis worksheet

You write the code. Each stage says what to build, why, the formula and how to check it.
`analysis.py` has empty functions for stages 1 to 4, and `python selfcheck.py` compares them with
known answers. From stage 5 on, the code and the plots are your own design.

Set-up: `python -m pip install numpy pandas matplotlib scipy` (and `scikit-learn` for the optional step of stage 11)

`../sample_data` holds SIMULATED logs so you can test your code before Friday. Never present them.
The column names are explained in `../docs/LOG_FORMAT.md`.

## Stage 1. Time on air (`toa_ms`)

**What.** How long one packet occupies the channel.
**Why.** It sets the bit rate, the energy per packet and, through the duty cycle, how often you may send.
**Formula** (Semtech SX1261/2 datasheet, section 6.1.4):

1. Symbol time: Ts = 2^SF / BW
2. Low data rate optimisation: DE = 1 when Ts is 16 ms or longer, otherwise 0
3. Payload symbols = ceil( max(8 PL + 16 - 4 SF + 8 + 20, 0) / (4 (SF - 2 DE)) ) x CR
   (PL = payload bytes, 16 = checksum bits, 20 = explicit header, CR = 5 to 8)
4. Time on air = (preamble + 4.25 + 8 + payload symbols) x Ts

**Check.** SF7, 125 kHz, 4/5, 20 bytes: 56.576 ms. SF12: 1318.912 ms. `selfcheck.py` tests nine cases.

## Stage 2. Load a log folder (`load_folder`)

**What.** One folder is one board in one logger session. Read every CSV file in it into a table.
**Check.** `selfcheck.py` loads `sample_data/sweep_node2_receiver` and counts the rows.

## Stage 3. Delivery ratio with an honest interval (`wilson_interval`, `delivery_table`)

**What.** Share of packets received per setting: `ok / n` from the receiver's SLOT lines.
**Why an interval.** With 40 packets one percentage says little. "0 of 40" does not prove 0 %.
**Why Wilson.** The textbook interval p +- z sqrt(p(1-p)/n) has zero width at 0/40 and 40/40 and can
leave the range 0 to 1. The Wilson score interval does not.
**Formula.** z is the normal quantile at 0.5 + conf/2 (1.96 for 95 %), p = k/n:

- centre = (p + z^2 / 2n) / (1 + z^2 / n)
- half = z sqrt( p(1-p)/n + z^2 / 4n^2 ) / (1 + z^2 / n)
- interval = centre - half to centre + half

**Check.** 13 of 40 gives 0.2008 to 0.4798. 0 of 40 gives 0 to 0.0876.
**Watch out.** Leave out slots of a stopped run. Report `crc_fail` separately: "detected but damaged"
is a different failure from "never detected".

## Stage 4. Signal quality: mean with confidence interval (`mean_ci`)

**Formula.** mean +- t s / sqrt(n), with s the sample standard deviation (n - 1 in the denominator)
and t the Student quantile at 0.5 + conf/2 with n - 1 degrees of freedom.
**Check.** [1, 2, 3, 4, 10] gives 4.0 +- 4.3899.

Four traps. Name them in the talk:

1. **Survivor bias.** RSSI and SNR exist only for packets that arrived. Where delivery is 30 %, the
   survivors are the lucky ones and their mean is too high. Compare signal levels where delivery is near 100 %.
2. **High SNR readings carry no information.** Semtech's LoRa FAQ treats anything above +5 dB as simply
   "plenty of signal". Strong links all look alike.
3. **Below the noise floor RSSI shows the noise.** When SNR is negative, the signal power is roughly RSSI + SNR.
4. **`lna 1` on a Heltec** raises RSSI by about 21 to 25 dB. Never mix `lna 0` and `lna 1` data.

## Stage 5. Time on air: measured against the formula

`TX.csv` of the transmitter has `toa_meas_us` (measured by the board) and `toa_calc_us`. Compare them
with your stage 1 function for every setting. They should be close: quantify the difference. If there is a
constant offset, say where it could come from (the radio needs time to start; the "done" signal has a delay).

## Stage 6. The trade-off: speed against reach

Per setting and spot:

- bit rate while sending = 8 PL / time on air
- goodput = delivery ratio x that bit rate
- long-run goodput = goodput x duty-cycle limit (0.10 in our band)
- energy per delivered packet is proportional to time on air / delivery ratio (at fixed power)

Plots worth making: delivery ratio against SF with the Wilson interval as error bars, one line per spot;
goodput against SF. Which setting is best at each spot, and does "best" change if every packet must arrive?
**Check with the sample:** SF7 at 125 kHz sends 2828 bit/s, and with 13 of 40 delivered the goodput is 919 bit/s.

## Stage 7. Link budget and path loss

- Margin = mean SNR - demodulation limit of that SF (-7.5, -10, -12.5, -15, -17.5, -20 dB for SF7 to SF12).
- Path loss = transmit power - received power. State what you assume: antenna gains unknown, power nominal.
- Free space for comparison: 32.44 + 20 log10(f in MHz) + 20 log10(d in km).
- With three or more distances: fit loss(d) = loss(d0) + 10 n log10(d / d0). The exponent n is 2 in free
  space and typically 3 to 4 indoors or in streets.
- Predict the distance at which each SF runs out of margin and compare with what you saw.
- A stronger version: the SNR of a link should not depend on the SF (same bandwidth, same noise). Take each
  spot's SNR from the slowest setting, where every packet arrived, and plot the delivery ratio of every SF
  against its margin (that SNR minus the SF's limit), all spots in one plot. Do the points fall on one
  curve? Fit a logistic curve to them: its midpoint is your measured limit, to set against the datasheet's.
  Check the assumption first, at a spot where two SFs both deliver everything.

## Stage 8. Ping: round trip and both directions

`PING.csv`: compare `rtt_us` with twice the time on air (the rest is the answering board turning around),
and `rssi_dbm`/`snr_db` with `peer_rssi_dbm`/`peer_snr_db`. Is the link the same in both directions?
If not, why (different boards, antennas, amplifier setting)?
**Check with the sample:** at SF9 the round trip is 373.3 ms on average, 2.6 ms more than twice the time on air.

## Stage 9. Self-adapting link

`ADR.csv` of the gateway (`uplink` lines) and of the node (`acked`, `no_answer`).

- Plot SNR and SF against time: the story of the walk.
- Airtime actually used = sum of the time on air of every uplink at its SF (12-byte packets). Compare with
  the same number of packets at fixed SF12. How many would have been lost at fixed SF7 (SNR below -7.5 dB)?
- How long does the link take to react to a drop? How many `fallback` and `no_answer` events?
- Design question: what would a smaller margin than 6 dB change? You can edit `config.h` and try.

**Check with the sample:** 241 uplinks, 45.5 s of airtime, 16.3 % of what SF12 would have used.

## Stage 10. Collisions

Inputs: `RX.csv` of the receiver and `TX.csv` of the interferer.

- A packet was "hit" if the interferer's TX log has a `shadow` line with the same run, slot and seq.
- Delivery ratio of hit packets and of clean packets, per slot, with Wilson intervals. The clean
  packets are the control group: they must be near 100 %, or the link itself is the problem.
- Power difference at the receiver = (RSSI of T - RSSI of I from your `hello` check) + (power of T - 14) - (power of I - 14).
- Plot delivery of hit packets against power difference. Where is the step? The literature reports
  that the stronger packet survives when it is about 6 dB above the other, and that different spreading
  factors barely disturb each other. Does your data agree?
- Timing check (the run with `off=900`): for each packet number that both sent, take the receiver's
  `t_us` of the interferer's packet minus that of the data packet, minus 900 ms. The mean is the
  alignment error of the two transmitters, the slope over time is their clock drift.

**Check with the sample** (remember: simulated rule, not physics): run 4609 slot 0, clean 20/20, hit 14/20;
slot 2, hit 0/20; timing check mean -0.39 ms with a drift of -14 microseconds per second.

## Stage 11. Motion detection (experimental)

Input: `RX.csv` of the fast stream (about 5 packets per second).

1. Baseline = rolling median of RSSI over the last 10 s or so. Deviation = RSSI - baseline.
2. Noise level = rolling median of |deviation| (the MAD). Flag a packet when |deviation| is above k times that.
3. An event = at least m flagged packets in a row. Merge events that are close together.
4. Test on a series you make yourself first: -60 dBm, noise of 1 dB, three dips of 5 dB lasting 2 s each.
   Your detector must report exactly three events. Then tune k and m and say how you chose them.
5. On the real capture, compare the events with your `! cross` notes: hits, misses, false alarms.
6. Missing packet numbers (gaps in `seq`) are a second signal. So is SNR.
7. Optional, a learned detector. Cut the stream into windows of 5 s. For each window compute a few numbers
   (spread of RSSI, largest dip below the baseline, missing packets, mean SNR). Label a window 1 if one of
   your `! cross` notes falls in it, else 0. Train a small classifier (logistic regression in scikit-learn)
   on the first capture and test it on the second one, never on windows it has seen. Report hits, misses
   and false alarms next to those of the threshold detector. With ten crossings the uncertainty is large: say so.

A result such as "works across a doorway, not along an open corridor" is a finding. Report what you saw.

## Stage 12. The Waveshare pens

**What.** One small result per test of `../docs/WAVESHARE.md`. The files are described there.

1. Pen-to-pen link. Join `PEN_TX.csv` (sent) with `PEN_RX.csv` (received, `ok` = 1) on `run` and `seq`.
   Delivery ratio with your interval from stage 3, next to the Heltec run on the same frequency and power.
   Before you call one "better", list what differs: antenna, receiver, the pen's unknown extra bytes.
2. Can our board hear the pen. A table: frequency, sync word, chirp direction, `len` minus the bytes you
   sent, the first bytes. If nothing was readable: do the `SENSE` lines line up with the times in
   `PEN_TX.csv`? Take the time from each `SENSE` line to the nearest pen message and compare it with
   what random times would give.
3. Crystal drift. `ferr_hz` of `HEAR.csv` over `pc_time`, in parts per million (ferr / 866e6 x 1e6), with
   your `! hand` and `! window` notes as vertical lines. Only if the known-offset check passed.
4. Foreign interferer. The list of all packets comes from the transmitter's `TX.csv`. Mark each one as hit
   (it is in `PEN_HIT.csv`: same `run`, `slot`, `seq`) or untouched, and as received (it is in the
   receiver's `RX.csv` with `crc_ok` = 1) or lost. Delivery of hit and untouched packets per power step,
   with intervals. Compare with stage 10, where the interferer was one of our own boards.

**Check.** Test 1: your count equals the one `pen.py recv` printed. Test 4: hit plus untouched equals `n`
per slot, and the number of hit packets equals the rows of `PEN_HIT.csv` for that run.
**Limits to state.** About 19 hits per power step, nominal powers, pen timing known to a few milliseconds,
one spot, one afternoon.

## Before you present

- Every number comes with n and an interval. Every axis has a unit.
- Each run has its notes: spot, distance, obstacles, antenna orientation, `lna`, firmware version.
- No simulated data anywhere in the results.
- Each of you can explain every function you wrote.
