# LoRa - Physical Layer / LoRa - Camada Física

| | |
|---|---|
| Course | Comunicações Móveis (Mobile Communications), code 42080, Universidade de Aveiro, 2026/27 |
| Teachers | Daniel Corujo, Francisco Fontes |
| Group | 11 |
| Members | António Caetano, João Pinto, Nilabh Pandey, Sparsh Sopory |
| Topic | LoRa - Physical Layer |
| Presentation | 16 December 2026 |

## What this project is

We measure how the LoRa physical layer behaves on real hardware: what each spreading factor (SF)
costs in time on air, where a link starts to fail, how a link can adapt by itself, and what happens
when a foreign LoRa device transmits on top of ours.

Two or three boards with an SX1262 radio send each other numbered packets on every setting we ask
for and log what arrives. A command is typed on one board over USB and the others follow by radio.
A logger on the PC saves everything as CSV files and shows a live page.

Hardware: 2 Heltec WiFi LoRa 32 V4, 1 Arduino Nesso N1, 2 Waveshare USB-TO-LoRa-HF pens.

## What is in here

| Path | What it does |
|---|---|
| `firmware/` | One program for the Heltec and the Nesso (VS Code + pioarduino). Runs the tests below and keeps the duty-cycle and power limits. |
| `tools/station.py` | Logger. Reads one board over USB, saves `raw.log` and one CSV per kind of line under `logs/`, serves the live page. |
| `tools/dashboard.html` | The live page: SNR of every packet, SF in use, packets received per setting, command box. |
| `tools/pen.py` | Drives a Waveshare pen with AT commands: `setup`, `send`, `recv`, `chat`, `delay`, `hit` (interferer synchronised to a running test). |
| `tools/sniff.py` | Sends `listen` commands in a loop to a running logger, to listen for other people's LoRa packets for hours. |
| `sim/` | PC simulation that runs the same test logic without hardware. Used to test the firmware. |
| `sample_data/` | SIMULATED logs for trying out analysis code. Never a result. |
| `analysis/` | Worksheet (12 stages), analysis functions and a self-check with known answers. |
| `docs/` | How it works, log format, measurement plan, pen tests, AI-use statement. |
| `logs/`, `firmware/logs/` | Our measurements, one folder per board and logger session. |

Which parts were built with an AI assistant and which are ours is stated in `docs/AI_USE.md`.

## Quick start

1. Flash each board: open `firmware/` in VS Code, pick `heltec_v4` or `nesso_n1`, Upload.
2. `python -m pip install -r tools/requirements.txt`
3. `python tools/station.py COM5 --site desk` (a page opens at http://localhost:8080)
4. Give each board its number once: `id 1`, `id 2` (the Nesso is 3).
5. Type `hello`, then for example `run sf=7-9 n=20 to=2`. The files appear under `logs/`.

## Commands of the firmware

| Command | What it does |
|---|---|
| `hello` | Who is listening? Quickest link check. |
| `run <settings>` | Sweep: `n` numbered packets on every combination of the settings. |
| `ping <settings> to=2` | Like `run`, but every packet is answered: both directions and round-trip time. |
| `adr to=3 time=300` | Self-adapting link: the spreading factor follows the signal quality. |
| `shadow pwr=8 every=2` | Makes this board an interferer for every sweep it hears. |
| `listen freq=866.0 sf=7` | Receive only: prints every LoRa packet on that channel, also foreign ones. |
| `plan`, `stop`, `info`, `id <n>` | Timetable of a run, end a test, board settings. |

Settings: `sf=7-12` `bw=125,250` `cr=5,8` `pwr=14,8` `len=20` `n=40` `freq=869.525` `to=2` `rev=1`.
Details are in `docs/HOW_IT_WORKS.md` and `docs/LOG_FORMAT.md`.

## What we measured

All runs: 125 kHz, coding rate 4/5, 20-byte packets, 14 dBm unless stated. Folder names are under `logs/`.

| # | Experiment | How | What came out | Logs |
|---|---|---|---|---|
| 1 | Strong link, all spreading factors | `run sf=7-12 n=20` at a desk and at a fixed outdoor spot (about -80 dBm) | Every packet arrived on SF7 to SF12. Time on air grows from 57 ms (SF7) to 1319 ms (SF12). | `*_library*`, `*_range_spot1`, `*_range_base` |
| 2 | Heltec with Nesso at home | `run sf=7-9 n=20` between two rooms, Nesso on battery | 60 of 60 on two days, while the signal level differed by about 20 dB between the days. | `*_home_bedroom-kitchen`, `firmware/logs/` |
| 3 | 2 km between two homes | `hello` at SF12, indoors | No answer in 6 attempts. | `*_node2_home_nilabh` |
| 4 | Range walk | `ping sf=7,9,11 n=20` while both ends were moving, signal down to -104 dBm | Low spreading factors lose first: 6 to 17 of 20 pings answered at SF7, 20 of 20 at SF11 in the complete runs. Both ends moved, so it is a walk, not a fixed-spot comparison. | `*_range_spot2`, `*_range_base` |
| 5 | Adaptive link | `adr to=3 time=300 rev=1`, someone walks away with the Nesso and back | The link stayed on SF7 while strong, went up to SF12 at the far point (SNR between -5 and -20 dB there), and returned to SF7 on the way back. | `*_adr_walk*` |
| 6 | Our board reads a commercial pen | Pen sends, Heltec in `listen` with `scan=1` | The Heltec decodes the pen: standard LoRa, sync word 0x12, 4 extra bytes in front. Channel 18 is 868.0 MHz, channel 16 is 866.0 MHz. | `*_node2_pen_listen` |
| 7 | Pen as a foreign interferer | `pen.py hit` transmits on top of every second packet of `run freq=866.0 sf=7 pwr=14,10,4 n=40` | 57 packets hit, 11 lost. None of the 63 untouched packets was lost. Once the pen was the stronger signal, every hit packet was lost (capture effect). | `*_node1_jam`, `*_pen_hit_jam` |
| 8 | Pen crystal drift | Pen sends 110 messages, Heltec logs the frequency offset of each; pen taken outside into the cold and back | 109 heard. Offset about -2.3 kHz (-2.7 ppm) indoors, about -4.1 kHz (-4.7 ppm) in the cold, then slowly back toward -3.3 kHz. A few readings are outliers. | `*_pen_drift*` |
| 9 | Pen to pen, and chat | `pen.py send` / `recv`, then `pen.py chat` on two laptops | 19 of 19 in both directions (the first message after set-up is never sent by the pen). Chat works; text is limited to plain ASCII. | `*_pen_send_desk`, `*_pen_recv_desk`, `*_pen_chat*` |
| 10 | Other LoRa devices in the air | `sniff.py`: `listen` on 868.1, 868.3, 868.5 MHz, SF7 to SF12, LoRaWAN sync word | At home: 9 hours, 54 settings, no packet. On campus (DETI, ground floor): 1 hour, 35 settings, 2 messages from 2 different devices of The Things Network (SF8 and SF9, about -96 dBm). |

## Rules the tools keep

- Boards: 869.525 MHz by default (sub-band 869.4 to 869.65 MHz, 10 % duty cycle, ERC Rec. 70-03 Annex 1).
  Other frequencies only inside an EU868 sub-band with that band's duty cycle. Never more than 14 dBm.
- Pens: `pen.py` sets 10 dBm before anything is sent and paces messages for the 1 % duty cycle on 866.0 MHz.
- `listen` and `sniff.py` never transmit. Packets of other people's devices are counted, not published.

## Limits

- RSSI is not comparable between board types: over the same link the Nesso reads 18 to 19 dB more than the Heltec.
  We compare SNR. The real output power of the Heltec amplifier was not measured.
- On weak links the Heltec RSSI stops near -104 dBm while the SNR keeps falling.
- Sample sizes are small (20 or 40 packets per setting) and each place was measured once.
- The interferer run shows the capture effect, not a clean threshold: the signal level moved during the run.
- The log of the range base ends 5 minutes before the last run finished; that run has one side only.
- None of the sessions of 13 December has notes on place and distance in the log itself.

## Versions

- 1.2 `listen` command, `tools/pen.py`, `tools/sniff.py`, `docs/WAVESHARE.md`. Logger stamps each line within milliseconds.
- 1.1 Exact common start time for both ends, logger and live page.
- 1.0 First firmware.