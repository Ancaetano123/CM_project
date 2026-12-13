# The Waveshare pens: four tests

The two USB-TO-LoRa-HF (B) pens have the same radio chip as our boards (SX1262) but closed firmware.
You set them up with AT commands and they send whatever you type. Two tools handle them:

- `tools/pen.py` drives a pen from the PC: set-up, numbered messages, receiving, chat, interferer.
- The firmware command `listen` (new in version 1.2) lets a Heltec or the Nesso receive LoRa packets
  that are not ours, and reports what it noticed when it could not read them.

**Status, 13 December 2026:** written and tested in the PC simulation and against a simulated pen.
Nothing here has run on a real pen, and `listen` has not run on a real board. Keep the `raw.log` of
every session: if something behaves differently from this page, that file shows why.

## What is known about the pen

| Fact | Where it comes from |
|---|---|
| SX1262 inside, LoRa only, no LoRaWAN, "only supports" its own product family | vendor wiki |
| AT commands at 115200 baud. `+++` enters command mode, `AT+EXIT` leaves it and applies the settings | vendor wiki |
| SF 7 to 12, bandwidth 125/250/500 kHz, coding rate 4/5 to 4/8, power 10 to 22 dBm. Factory power: 22 dBm | vendor wiki |
| Channel 0 to 80 for 850 to 930 MHz. Factory channel 18 is 868 MHz | vendor wiki |
| Frequency = 850 MHz + channel | follows from the line above, but is not stated. Test 2 checks it |
| The "B" model has a plain crystal instead of a temperature-compensated oscillator (0 to 50 °C) | vendor documentation |
| What the pen answers to a command, its sync word, the bytes it adds on the air, the format of its RSSI value, its delay before transmitting | not documented. The tests below find out |

Wiki: https://www.waveshare.com/wiki/USB-TO-LoRa-xF

## Rules

1. Screw the antenna on before you plug a pen in. Do not hold its KEY button while plugging in
   (the wiki uses that for firmware update and factory reset).
2. Only transmit through `pen.py`. It sets the power to 10 dBm first. The factory setting of 22 dBm
   is far above the 14 dBm (25 mW) allowed here. If the pen does not answer the set-up, `pen.py`
   sends nothing more (the two set-up words `+++` and `AT+VER` may go out once as a packet).
3. `pen.py` paces the messages for the 1 % duty cycle of this band: at least 7.7 s between messages at
   SF7 and 27 s at SF9. The airtime is an estimate, because the pen's extra bytes are unknown (16 are
   assumed). If test 2 shows that the pen adds more than 16, add `--overhead <that number>` to every command.
4. Unplug the pens during every Heltec or Nesso measurement that is not test 4.
5. Channels:

| Pen channel | Frequency | Sub-band (ERC Rec. 70-03, Annex 1) | Used for |
|---|---|---|---|
| 16 (default of `pen.py`) | 866.0 MHz | h1.4, 865 to 868 MHz: 25 mW, 1 % | all tests |
| 18 (factory) | 868.0 MHz | on the edge between h1.4 and h1.5 (both 25 mW, 1 %) | first step of test 2 only |

## Once per laptop

1. `git pull`, then flash firmware 1.2 on every board that will use `listen` (open the `firmware`
   folder in VS Code, Upload). `info` must show `fw=1.2`. Boards on 1.1 still work with it for all other tests.
2. Plug the pen in and find its port: `python tools\pen.py --list` (it is the port that appears when you plug it in).
3. `python tools\pen.py COM7 setup` and read the answers. Each line should show an answer and no error.
   No answer at all: try once with `--dtr`. Still nothing: keep the `raw.log` from `logs\..._pen_setup\`.

All commands below are typed in the project folder (the one that contains `tools`). `COM5` stands for
the board and `COM7` for the pen: use your own port names.

## Order

Do test 2 first. One person with one Heltec and one pen can do it in ten minutes. It shows that the
pen works, checks the channel rule, and decides whether test 3 and the delay measurement of test 4 are possible.

## Test 1: pen-to-pen link (a commercial module as reference)

Needs both pens and two laptops. Same spot and distance as one of your Heltec runs.

1. Receiver laptop: `python tools\pen.py COM7 recv --site spotA`
2. Sender laptop: `python tools\pen.py COM7 send --site spotA` (20 messages, 3.3 min)
3. The receiver prints the count, for example `run 3F2A: 18 of 20 received`. Ctrl+C ends it.
4. Repeat with `--sf 9` on both sides (8.9 min).
5. Heltec reference at the same spot, on the same frequency and nominal power:
   `run freq=866.0 sf=7,9 pwr=10 n=20 to=<other board>` (8.1 min).
6. Demo for the talk: `python tools\pen.py COM7 chat` on both laptops. Type a line, it appears on the other.

Limits: the pen gives no SNR, its RSSI value arrives as raw bytes of unknown format (column
`extra_hex`), and 20 messages give a wide confidence interval.

## Test 2: can our board hear the pen?

Needs one Heltec (firmware 1.2) and one pen. Keep them 1 m apart if you can.

1. Terminal 1: `python tools\station.py COM5 --site pen_listen`
2. Terminal 2: `python tools\pen.py COM7 send --ch 18 --n 12 --site pen_listen` (one message every 10 s)
3. In the logger, right away: `listen freq=868.0 sf=7 scan=1 dwell=25` (100 s). It tries the two
   common sync words (0x12 private, 0x34 public), each with normal and mirrored chirps.
4. Read the four `LISTEN,step` lines:

| What you see | What it means |
|---|---|
| `packets` above 0 in one step | The board reads the pen with that sync word. The `HEAR` lines show the bytes. `len` minus the 20 bytes you sent is what the pen adds to every message. |
| `packets=0` everywhere, `preamble_only` above 0 | LoRa with SF7 and 125 kHz is on the air, but the sync word is neither 0x12 nor 0x34. Optional: `listen freq=868.0 sf=7 scan=all dwell=12` tries all 256 sync words (up to 51 min, the pen must keep sending: `--n 320`). |
| `header_error` above 0 | The sync word matched, but the packet header is not standard LoRa. |
| everything 0 | Does the pen transmit at all (its TXD light flashes; the other pen receives it with `recv`)? Then try 250 kHz on both sides (`--bw 250` and `bw=250`): a crystal that is far off frequency is tolerated better. |

5. If the board heard the pen, check the channel rule: `python tools\pen.py COM7 send --n 4 --site pen_listen`
   (channel 16) and `listen freq=866.0 sf=7 sync=<the one that worked> time=45`. Heard again: frequency = 850 MHz + channel holds.

"Not readable" is a result too: same chip, same modulation, and still locked to one vendor.
`preamble_only` lines can also come from noise. They count as evidence when they line up with the
pen's messages (compare the times with `PEN_TX.csv`).

## Test 3: crystal drift (only if test 2 worked)

The board reports a frequency offset for every packet it reads (`ferr_hz`). The pen has a plain
crystal, so its offset should be large and should move with temperature.

**First check that the reading can be trusted.** In our logs so far `ferr_hz` only shows a few small
fixed values (1, 3, 7 and 23 Hz, the same in both directions). Either the two boards agree very
closely or the reading is not usable. A known offset settles it (2 minutes, two boards, no pen):

1. Board A (1.2): `listen freq=866.01 sf=7 time=120` (tuned 10 kHz off on purpose)
2. Board B, right away: `run freq=866.0 sf=7 pwr=10 n=10` (no `to=`: it starts without a partner after 22 s, then 1 min)
3. The `HEAR` lines on A should show `ferr_hz` near 10000 (plus or minus). If they show a few Hz
   again, the reading is not usable: say so in the report and skip the rest of this test.

Then the drift:

1. Logger: `listen freq=866.0 sf=7 sync=<the one that worked> time=1200` (20 min)
2. Pen: `python tools\pen.py COM7 send --n 110 --site pen_drift` (18 min). Start with a pen that
   was unplugged: it also drifts while it warms up.
3. Type notes in the logger while it runs: `! room` at the start, after 5 min hold the pen in your closed
   hand and type `! hand`, after 5 more min put it at an open window and type `! window`, then `! room`.
   Hand-warm and window-cold are enough. No hairdryer, no freezer, no water.
4. Result: column `ferr_hz` of `HEAR.csv` over time. 866 Hz is 1 part per million at 866 MHz.

## Test 4: the pen as a foreign interferer

Two unsynchronised devices at 1 % duty cycle collide on about 2 % of the packets, which is too rare
to measure in an afternoon. So `pen.py hit` synchronises from the PC: it reads the transmitting
board's log, predicts when the next packet starts, and sends a pen message on top of every second one.

Needs two boards, two laptops and one pen. The pen sits on the transmitter's laptop, so both
signals reach the receiver from the same distance.

First, once: measure the pen's delay (it needs some time between getting the bytes and transmitting).

1. Transmitter T (1.2) and the pen on laptop 1: `python tools\station.py COM5 --site jam`
2. In T's logger: `listen freq=866.0 sf=7 sync=<the one that worked> time=90`
3. Second terminal: `python tools\pen.py COM7 delay --site jam` (6 messages, 1 min). It ends with
   a line such as `For test 4:  hit --delay-ms 35`.

Then the run:

1. Laptop 2, receiver R: `python tools\station.py COM6 --site jam`
2. Laptop 1, second terminal: `python tools\pen.py COM7 hit --delay-ms <your value> --site jam`
3. In T's logger: `run freq=866.0 sf=7 pwr=14,10,4 n=40 to=<R>` (11.3 min). T is nominally 4 dB above,
   level with and 6 dB below the pen.
4. `pen.py` prints every hit (19 per power step). Ctrl+C when the run has ended.
5. Result: `PEN_HIT.csv` lists the packets that were hit (run, slot, seq). Compare the delivery of
   hit and untouched packets in R's `RX.csv`, per power step. The untouched ones are the control group.

Things to know:

- No delay value, because the board cannot read the pen? Use `hit --offset-ms -150` and `n=80`
  (22.7 min for the three powers). The pen then starts well before the test packet and outlasts it,
  but its duty cycle only allows a hit on every sixth packet.
- The powers are nominal. For the real difference at R: `listen freq=866.0 sf=7 sync=<the one that worked> time=40`
  on R (1.2) while the pen sends 3 messages gives the pen's RSSI at R. The `RX` lines give T's RSSI.
- `pen.py` picks the message length so that the pen's message outlasts the test packet. If its own
  duty cycle does not allow a hit, it leaves that packet alone and says so.
- Timing is good to a few milliseconds at best: the logger's time stamps and the delay value both
  include USB transfer times that are assumed, not measured.
- Variants: `--sf 9` on the pen against `sf=7` on the boards (different spreading factors),
  `--offset-ms -100` (the pen starts first), `--offset-ms 30` (the pen starts inside the packet).

## Files

Every `pen.py` session writes a folder `logs\<date>_<time>_pen_<command>_<site>\`:

| File | Content |
|---|---|
| `raw.log` | every byte to (`>`) and from (`<`) the pen, with PC time, as hex and as text |
| `PEN_TX.csv` | one row per message sent: `pc_time, site, kind, run, seq, n, len, sf, bw_hz, ch` |
| `PEN_RX.csv` | one row per message received: `pc_time, site, kind, run, seq, n, ok, len, extra_hex, sf, bw_hz, ch` |
| `PEN_HIT.csv` | test 4, one row per hit: `pc_time, site, run, slot, seq, len, sf, bw_hz, ch, planned_start, offset_ms, delay_ms, late_ms, period_s` |
| `PEN_DELAY.csv` | delay measurement, one row per message heard: `pc_time, site, run, seq, len_sent, len_heard, recognised, sf, bw_hz, ch, heard_after_ms, airtime_ms, delay_ms` |

`seq` starts at 0 (the screen counts from 1). `kind` is W for numbered messages, C for chat, J for hits.
`ok` is 1 when the message's own checksum is right. `extra_hex` holds bytes the pen printed after the
message, which is where its RSSI value should be. In `PEN_HIT.csv`, `run`, `slot` and `seq` are those
of the test packet, `pc_time` is the moment the bytes went to the pen, and `late_ms` says how far that
was from the plan. The board's `HEAR` and `SENSE` lines are described in `LOG_FORMAT.md`.

## If something fails

| What you see | What to do |
|---|---|
| `The pen did not answer` | Right port? Close SSCOM or any other terminal. Unplug and plug the pen. Try `--dtr`. |
| `The pen refused: ...` | Nothing was sent. The `raw.log` of that session has the pen's exact answers. |
| `recv` shows nothing | Same `--sf`, `--bw` and `--ch` on both pens? Does the sender's TXD light flash? Move closer. |
| Messages arrive as "bytes that are not one of our messages" | The pen changed or split the text. The `raw.log` shows how. |
| `ERR,listen: the channel must lie inside 863 to 870 MHz` | `listen` only accepts that band. |
| The board ignores `hello` and `run` from others | It is still in `listen`. Type `stop`. |
| `hit` or `delay` says `no logger folder under ...` | Start `station.py` and `pen.py` from the same project folder. |
| `hit` says a board `does not transmit` and nothing else | The transmitting board's logger must run on the pen's laptop. |
| `hit` prints "too late to hit it" often | The PC is busy. Close other programs. The logger must be the one from this version (1.2). |
| `delay` says `no HEAR line from a board` | Is `listen` still running, on the same frequency, SF and bandwidth, with the sync word of test 2? |
