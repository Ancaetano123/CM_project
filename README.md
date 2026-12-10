# LoRa physical layer test bench

Two or three boards with an SX1262 radio send each other numbered packets on every LoRa setting
you ask for, and log what arrives. You type a command on one board over USB; the others follow by
radio. A logger on the PC saves everything as CSV files and shows a live page.

Comunicações Móveis 2026/27, group 11, topic "LoRa - Physical Layer".

## What is in here

| Folder | What it is | Origin |
|---|---|---|
| `firmware/` | One program for the Heltec WiFi LoRa 32 V4 and the Arduino Nesso N1 (VS Code + pioarduino) | built with an AI assistant, see `docs/AI_USE.md` |
| `tools/` | `station.py`, the logger with the live page | built with an AI assistant |
| `sim/` | PC simulation that runs the same test logic without hardware (Linux or WSL) | built with an AI assistant |
| `sample_data/` | SIMULATED logs for trying out analysis code. Never a result. | made with `sim/` |
| `analysis/` | Worksheet, function skeleton and self-check for the analysis | the code is ours |
| `modem_sim/` | Worksheet, skeleton and self-check for a LoRa modem simulation | the code is ours |
| `docs/` | How it works, log format, measurement plan, AI-use statement | |

## Quick start

1. Flash each board: open `firmware/` in VS Code, pick the environment (`heltec_v4` or `nesso_n1`), Upload.
2. On the PC: `python -m pip install -r tools/requirements.txt`
3. Find the port: `python tools/station.py --list`
4. Start the logger: `python tools/station.py COM5 --site desk` (a page opens at http://localhost:8080)
5. Give each board its number once: type `id 1` on one, `id 2` on the other (the Nesso is 3).
6. Type `hello`. The other board answers with its signal readings.
7. Type `run sf=7-9 n=20 to=2`. The CSV files appear under `logs/`.

## Commands

Type them in the logger (or any serial monitor at 115200 baud). Only one board gets the command.

| Command | What it does |
|---|---|
| `hello` | Who is listening? Quickest link check. |
| `plan <settings>` | Shows the timetable and duration of a run. Sends nothing. |
| `run <settings>` | Sweep: `n` numbered packets on every combination of the settings. |
| `ping <settings> to=2` | Like `run`, but every packet is answered: round-trip time and both directions. |
| `adr to=3 time=300` | Self-adapting link for 300 s: the spreading factor follows the signal. |
| `shadow pwr=8 every=2` | Makes this board an interferer for every sweep it hears. `shadow off` ends it. |
| `stop` | Ends the test (type it on the transmitting board and the receiver is released too). |
| `info`, `id <n>`, `pwr <dBm>`, `lna 0/1`, `rdv <sf>`, `beep 0/1` | Board settings. |

Settings (all optional): `sf=7-12` `bw=125,250` `cr=5,8` `pwr=14,8` `len=20` `n=40`
`freq=869.525` `dc=10` `to=2` `rev=1`. Lists use commas, ranges a dash.
`to=` is the node that must confirm the start (leave it out and every board in range takes part).
`rev=1` swaps the roles: the other board transmits, this one receives.

## Rules the firmware keeps for you

- Frequency 869.525 MHz by default: the sub-band 869.4 to 869.65 MHz allows 10 % duty cycle
  (ERC Recommendation 70-03, Annex 1, band h1.7). After a packet of length T the next one starts
  no earlier than T / 0.10 after this one started.
- Never more than 14 dBm at the antenna connector.
- Other frequencies are accepted only inside an EU868 sub-band, with that band's duty cycle.

## Status

- Compiles for both boards (pioarduino platform 55.03.313, RadioLib 8.0.0).
- The test logic passed a PC simulation (`sim/`): sweeps, ping, self-adapting link, interferer, stop, clock drift.
- First run on the real boards: (date, who, what you saw) <- fill this in.
- Not verified on hardware: real output power and RSSI calibration of the Heltec amplifier, the
  oscillator voltage of the Nesso N1.

## Versions

- 1.1 Both ends now count exactly the same time to the start of a test (was up to 10 ms apart; matters for
  the interferer). `stop` during the countdown releases the other board. No false "fallback" entry at the end
  of an adaptive session. Logger and live page added.
- 1.0 First firmware.
