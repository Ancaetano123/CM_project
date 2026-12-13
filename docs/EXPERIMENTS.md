# Measurement plan

Type `plan <settings>` before any run: it shows the duration without sending anything.
Durations below come from that command (20-byte packets, 10 % duty cycle).

## At the desk, before you go anywhere (15 minutes)

1. Screw the antennas on before powering a board. Keep boards at least 2 m apart.
2. Give the boards their numbers once: `id 1` and `id 2` on the Heltecs. The Nesso is 3. Label them.
3. `hello` from each board. You should see the other boards answer. At the desk we saw an SNR of about +5 dB (10 and 11 December).
4. One short test: `run sf=7-9 n=20 to=2` (1.2 minutes). Check that `logs/` got a folder with `RX.csv` on the receiving side.
5. Make sure the laptop clocks are synchronised (Windows: Settings, Time, "Sync now"). The `pc_time` column joins logs of two laptops.
6. One logger per board. A second logger on the same laptop needs `--web-port 8081`.
7. Leave `lna 0` (the default) for everything you want to compare.

## Core measurements: three spots (about 25 minutes each)

Spots, following João's proposal: A outdoors with line of sight, B indoors on the same floor, C indoors across floors.
Choose them so that not everything arrives: the interesting spot is the one where SF7 starts to fail.

At each spot:

1. Write a note: `! spot B, corridor floor 2, 35 m, two walls, antennas vertical, heights 1 m, lna 0`
2. `hello` (if nobody answers at SF12, the spot is out of range: move closer)
3. `run sf=7-12 n=40 to=2` (18.5 minutes; with `n=30` 13.9 minutes, with `n=20` 9.3 minutes)
4. `ping sf=7,9,11 n=20 to=2` (3.3 minutes): round-trip time and both directions
5. If some settings landed between 10 % and 90 %, repeat only those with more packets,
   for example `run sf=7-9 n=100 to=2` (5.8 minutes). More packets where it matters gives narrow intervals.

Only one laptop? Type the commands on the board with the laptop and add `rev=1`: the far board
transmits, yours receives and logs. `ping` gives you the far side's readings as well.

## Settings sweeps at one spot (pick the spot where delivery is partial)

| Question | Command | Duration |
|---|---|---|
| Bandwidth | `run sf=7-10 bw=125,250 n=40 to=2` | 7.2 min |
| Power | `run sf=7-9 pwr=14,8,4 n=40 to=2` | 7.0 min |
| Coding rate and power | `run sf=10 cr=5-8 pwr=14,8 n=40 to=2` | 23.1 min (shorter with a lower SF) |
| Packet length | `run sf=9 len=12,50,120,250 n=30 to=2` | 11.7 min |

## Extra 1: self-adapting link (10 minutes)

1. Laptop on a Heltec (the gateway). The Nesso on battery is the node. Someone carries it.
2. On the laptop board: `adr to=3 time=300 rev=1`
3. One minute close by, then walk away until the Nesso's screen shows SF11, SF12 or "no answer", then walk back.
4. Type notes at the turning points: `! turning back at the stairs`

## Extra 2: collisions (20 minutes, three boards)

Receiver R with the laptop, transmitter T, interferer I. A second laptop on I is needed to save its TX log.

1. Place T and I at similar distances from R (5 to 10 m each, a few metres between them).
   `hello` on R: compare the RSSI of the two answers. Move a board until they are within about 2 dB, or note the difference.
2. Timing check. On I: `shadow every=2 off=900`. On T: `run sf=9 n=30 to=<R>` (0.9 min).
   No collisions happen here. The analysis (stage 10) gives the alignment error of the two transmitters and their clock drift.
3. Same spreading factor. On I: `shadow pwr=8 every=2`. On T: `run sf=7,9 pwr=14,8 n=40 to=<R>` (3.3 min).
   T is first 6 dB stronger than I, then equal.
4. More power steps for a curve. On I: `shadow pwr=14 every=2`, on T: `run sf=9 pwr=14,11,8,5 n=40 to=<R>` (differences 0, -3, -6, -9 dB).
   Then on I: `shadow pwr=5 every=2`, on T: `run sf=9 pwr=14,11,8 n=40 to=<R>` (+9, +6, +3 dB).
5. Different spreading factors. On I: `shadow sf=7 pwr=14 every=2`. On T: `run sf=9,10 n=40 to=<R>` (3.7 min).
6. Optional, time shift. On I: `shadow pwr=14 every=2 off=150`. On T: `run sf=10 pwr=8 n=40 to=<R>`: the interferer now arrives after the preamble of the test packet.
7. `shadow off` on I when you are done.

Keep these runs short. The two transmitters are aligned at the start of a run and then drift apart
by up to about a millisecond per minute. Use SF9 or higher when timing matters (one symbol is 4 ms or more).

## Extra 3: motion detection (15 minutes, experimental)

1. Two boards 5 to 10 m apart indoors, fixed on tables about 1 m high. Nobody near them.
2. `run sf=7 bw=250 len=12 n=2000 to=2` (6.9 minutes, about 5 packets per second)
3. First minute: nobody moves. Then one person crosses the direct line every 30 s; type `! cross` at each crossing.
   Then one minute standing in the line, then one minute empty.
4. A second capture with something else: a door opening and closing, or walking beside the line instead of across it.

## Extra 4: one kilometre between two homes

1. Far board at a window facing the other home, powered from a phone charger. No laptop needed there: an idle board listens.
2. Near board on the laptop, at a window. Both on the phone with each other.
3. `hello`. No answer: try `lna 1` on a Heltec, another window, or go outside. Note everything you tried.
4. If it answers: `ping sf=10,11,12 n=20 to=<far>` then `run sf=9-12 n=40 to=<far> rev=1` (the far board transmits, you log).
5. Measure the distance on a map and write it in a note. Line of sight or not?

At 14 dBm through buildings, one kilometre may work only at SF11 or SF12, or not at all. Either result is worth reporting with the link budget next to it.

## Extra 5: the Waveshare pens

Four short tests with the two USB pens, on 866.0 MHz at 10 dBm: pen-to-pen link, can our board hear
the pen, crystal drift, the pen as a foreign interferer. The steps are in `WAVESHARE.md`.
Unplug the pens during every other measurement.

## Demo in the presentation (about 4 minutes)

1. Laptop on the projector with the live page. `hello`: the other board answers.
2. `adr to=3 time=180 rev=1`. A teammate walks out of the room with the Nesso. The page shows the SNR falling and the spreading factor stepping up, then back down on the return.
3. Say what the audience sees: the time on air per packet at the current spreading factor against SF12.
4. If the radio misbehaves in the room: `python tools/station.py --replay logs/<your best adr run>/raw.log --speed 20` shows a recorded run on the same page. Tell the audience it is a recording.

## What to note at every run

Spot name, distance (map or paces), what is in between, antenna orientation and height, which board is where,
`lna` setting, firmware version (`info`), anything unusual (people, doors, rain).
