# How it works

Read this before the presentation. Everyone in the group should be able to tell it in their own words.

## The idea in nine stages

1. **One program, two roles.** Every board runs the same firmware. An idle board listens on fixed
   "rendezvous" settings: 869.525 MHz, 125 kHz, SF12, coding rate 4/5. These are the most robust
   settings used anywhere, so if any test setting can get through, the start of the test can too.
2. **You type a test on one board.** For example `run sf=7-12 n=40 to=2`. The board turns it into a
   timetable: one slot per setting, each slot holding 40 packets.
3. **The pause between packets comes from the law.** In this sub-band a device may transmit 10 % of
   the time. A packet with time on air T is followed by silence so that the next starts T / 0.10
   after this one started. Long packets (SF12: 1.3 s) therefore dominate the duration of a run.
4. **A START packet carries the whole plan.** 30 bytes: the settings, the number of packets and the
   time left until the test begins. The other board builds the same timetable and answers with an
   ACK. If no ACK comes, the START is sent once more after the duty-cycle pause. The test begins
   about 22 s after you press Enter (2.4 s if both boards were given `rdv 7` first).
5. **Both boards change settings by the clock, not by talking.** At the start time both go to slot 0,
   and at the end of each slot to the next one. A setting that does not get through at all cannot
   block the test: the receiver simply logs zero packets and moves on with the timetable.
6. **The receiver keeps its clock in step.** Every good packet has a known place in the timetable.
   The receiver compares "when it came" with "when it was due" and corrects its own timetable.
   That is why a three-hour run stays aligned although the two crystals differ.
7. **Everything is logged as text lines.** The receiver prints one line per packet (signal strength,
   signal-to-noise ratio, frequency error, checksum result, number of wrong bits) and one summary
   line per slot. The transmitter prints one line per packet with the measured time on air.
8. **The PC logger adds the wall clock.** `tools/station.py` stamps each line with the PC time, keeps the
   raw text and sorts the lines into CSV files. Logs from two laptops line up through that column.
9. **At the end both boards return to the rendezvous settings** and wait for the next command.

## The other modes

- **ping**: every packet is answered at once. The asker measures the round-trip time, and the answer
  carries the other side's signal readings, so one log shows both directions.
- **adr** (self-adapting link): the "node" sends a short packet, the "gateway" answers each one.
  The gateway keeps the last 3 signal-to-noise readings, takes the weakest, and picks the fastest
  spreading factor whose demodulation limit is at least 6 dB below it (8 dB when that means
  speeding up, so the link does not flap). The choice travels back in the answer and the node uses
  it for its next packet. Two packets in a row without an answer: the node goes back to SF12.
  The gateway does the same when the node stays silent for about two periods. Both ends therefore
  meet again at SF12 after a break.
- **shadow** (interferer): a third board that heard the START transmits on top of every second packet
  of the test, in the same time slot, with its own power and optionally its own spreading factor
  or a time shift. The untouched packets in between are the control group.
- **listen** (version 1.2): receive only, on one frequency between 863 and 870 MHz, with the sync word
  and chirp direction you choose. It does not expect our packet layout: every packet is printed as
  bytes (`HEAR`). The radio also raises a flag when it detects a preamble and when a header fails
  its check. When such a flag comes and no packet follows, the board prints a `SENSE` line. That
  separates "LoRa with this SF and bandwidth, but another sync word" from "nothing there". It cannot
  find the SF or the bandwidth by itself: one of each per command. While it listens the board hears
  no START and no hello.

## Which file does what (`firmware/src`)

| File | Content |
|---|---|
| `config.h` | The settings you may want to change (rendezvous, power limit, adaptive-link margins, board options) |
| `lora_math.h` | Time-on-air formula, demodulation limits, table of EU868 sub-bands |
| `packets.h` | Layout of the packets: 12-byte header, then filler bytes that the receiver can check bit by bit |
| `plan.h` | Reads a typed command, builds the timetable, packs and unpacks the START packet |
| `bench.h` | The test logic: hello, sweep, ping, adaptive link, interferer, stop, listen |
| `hal.h` | The few functions the test logic needs from a board (clock, radio, console) |
| `hal_esp32.h`, `radio.h`, `board.h`, `ui.h` | Those functions for the two real boards (RadioLib, pins, screen) |
| `main.cpp` | Start-up |

`sim/sim.cpp` implements the same `hal.h` functions on a PC with an invented radio channel. The
test logic in `bench.h` is compiled unchanged into both. That is how it was tested before any
board was flashed.

## Numbers worth knowing

| SF | Time on air of 20 bytes at 125 kHz | Bit rate while sending | Demodulation limit (SNR) |
|---|---|---|---|
| 7 | 56.6 ms | 2828 bit/s | -7.5 dB |
| 8 | 102.9 ms | 1555 bit/s | -10 dB |
| 9 | 185.3 ms | 863 bit/s | -12.5 dB |
| 10 | 370.7 ms | 432 bit/s | -15 dB |
| 11 | 741.4 ms | 216 bit/s | -17.5 dB |
| 12 | 1318.9 ms | 121 bit/s | -20 dB |

Each step up in SF roughly doubles the time on air and buys about 2.5 dB of sensitivity.
Doubling the bandwidth halves the time on air and costs 3 dB (twice the noise).

## The two boards

- **Heltec WiFi LoRa 32 V4**: SX1262 plus an extra amplifier chip between radio and antenna. The
  firmware subtracts that amplifier's nominal gain (13 dB) from the power you ask for, so `pwr=14`
  means about 14 dBm at the antenna. Lowest setting 4 dBm. Nobody measured the real output:
  treat power values as nominal. `lna 1` switches the receive amplifier in: RSSI then reads about
  21 to 25 dB higher, so compare SNR, and never mix `lna 0` and `lna 1` data.
- **Arduino Nesso N1**: ESP32-C6 with SX1262, screen, buzzer and battery. Power range -9 to 14 dBm.
  The screen shows the last packet. Good as the board you carry around.

## Questions you should be able to answer

1. Why does SF12 reach further than SF7, and what does it cost? (longer symbols collect more
   energy per bit: lower SNR limit; time on air and energy grow about 23 times)
2. What is the duty cycle and how does the firmware respect it? (10 % in 869.4 to 869.65 MHz;
   pause after each packet computed from its time on air)
3. How do the two boards agree on the settings without a cable? (START packet on rendezvous
   settings, then a timetable both compute)
4. What happens when a setting does not get through? (nothing blocks: time-driven slots)
5. Why log SNR and not only RSSI? (below the noise floor RSSI shows the noise, SNR still tells
   signal from noise; LoRa works at negative SNR)
6. How do you know a packet was lost and not just late? (numbered packets in a known slot)
7. What is the difference between "not detected" and "failed checksum"? (no preamble found, or
   found but the payload came out damaged; the log counts both)
8. Why is the measured time on air a little different from the formula, if it is? (radio start-up
   and interrupt delay)
9. How does the adaptive link choose a spreading factor, and why a margin? (see above; the margin
   covers fading between two packets)
10. What limits the accuracy of your results? (40 packets per setting, one place and one hour per
    spot, nominal power, uncalibrated RSSI, people moving)
11. Which parts did an AI tool build and which did you? (see `AI_USE.md`; be exact)
12. What can `listen` tell you about a device you do not control, and what not? (a preamble means
    same SF and bandwidth; a header means same sync word and chirp direction; a good checksum means
    a standard LoRa packet. It tells nothing about what the bytes mean)
