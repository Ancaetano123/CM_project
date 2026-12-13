# Log format

A board prints text lines over USB. The first word is the kind of line. `tools/station.py` writes every
line to `raw.log` with the PC time in front, and one CSV file per kind. Every CSV file starts with
three columns from the logger: `pc_time` (PC clock, ISO format), `node` (number of the board on this
logger), `site` (your `--site` label).

`t_us` is the board's own clock in microseconds since it was switched on. Clocks of two boards are not
related: compare boards through `pc_time` (good to some tens of milliseconds) or through packet numbers.
Logger 1.2 stamps a line within a few milliseconds of its arrival. Logs made with logger 1.1 (up to
12 December) can be up to 0.1 s late, each line by a different amount.

## RX: one line per packet received (receiver)

| Column | Meaning |
|---|---|
| `t_us` | moment the radio reported the end of the packet |
| `run`, `slot` | number of the test and of the setting inside it (0 for hello) |
| `type` | data, ping, pong, start, ack, adr_data, adr_ack, shadow, stop, or other (not one of ours) |
| `src` | node number of the sender, read from the packet (-1 if unreadable) |
| `cfg`, `seq` | slot number and packet number written in the packet by the sender |
| `sf`, `bw_hz`, `cr`, `len` | settings the receiver was using, and the packet length in bytes |
| `rssi_dbm` | signal strength of this packet |
| `snr_db` | signal-to-noise ratio of this packet (steps of 0.25 dB) |
| `ferr_hz` | frequency difference between the two boards, as the radio reports it. Not verified: see the check in `WAVESHARE.md`, test 3 |
| `crc_ok` | 1 = checksum correct, 0 = damaged |
| `bit_err` | number of wrong bits in the filler bytes (only when `crc_ok` is 0) |
| `tx_pwr_dbm` | power the sender says it used (data, ping and shadow packets) |

When `crc_ok` is 0, everything read from inside the packet (`type`, `src`, `cfg`, `seq`,
`tx_pwr_dbm`) may be wrong. The receiver's own columns stay valid.

## TX: one line per packet sent (transmitter)

`t_us` (start of the packet), `run`, `slot`, `type`, `seq`, `sf`, `bw_hz`, `cr`, `pwr_dbm`, `len`,
`toa_meas_us` (time from start to the radio's "done" signal), `toa_calc_us` (formula).

## SLOT: one summary line per setting (both ends)

`run`, `slot`, `role` (tx, rx, ping, pong), `sf`, `bw_hz`, `cr`, `pwr_dbm`, `len`, `n` (packets
planned), `toa_us`, `period_us` (start to start), `ok` (good packets of this slot), `crc_fail`
(damaged packets seen in this slot).

If a run was stopped (`RUN,stopped`), the SLOT line of the interrupted slot still shows the planned
`n`. Leave that slot out of the statistics.

## PING: one line per ping (asking board)

`t_us`, `run`, `slot`, `seq`, `sf`, `bw_hz`, `cr`, `len`, `toa_us`, `rtt_us` (start of the ping to end
of the answer), `rssi_dbm`, `snr_db` (answer as heard here), `peer_rssi_dbm`, `peer_snr_db` (ping as
heard there), `ok` (1 = answered; 0 = no answer, the signal columns are then 0).

## ADR: one line per event of the self-adapting link

`t_us`, `run`, `role` (node or gw), `seq`, `sf` (in use), `event`, `rssi_dbm`, `snr_db`,
`peer_rssi_dbm`, `peer_snr_db`, `next_sf`.

| Event | Printed by | Meaning |
|---|---|---|
| `uplink` | gateway | a packet from the node arrived; `next_sf` is the gateway's decision |
| `acked` | node | the answer arrived; `peer_*` are the gateway's readings of the node's packet |
| `no_answer` | node | no answer; after two in a row `next_sf` is 12 |
| `fallback` | gateway | the node stayed silent too long; the gateway goes to SF12 |

## HEAR: one line per packet received by `listen`

Any LoRa packet on the chosen channel, whoever sent it. Nothing is read from inside the packet.

| Column | Meaning |
|---|---|
| `t_us` | moment the radio reported the end of the packet |
| `freq_hz`, `sf`, `bw_hz` | what the board was listening on |
| `sync`, `iq` | sync word in use (0x12 is ours, 0x34 is LoRaWAN) and chirp direction (0 normal, 1 mirrored) |
| `len` | length of the packet in bytes |
| `rssi_dbm`, `snr_db`, `ferr_hz`, `crc_ok` | as in RX |
| `hex` | the first 64 bytes, two hex digits each |
| `text` | the same bytes as characters: letters, digits and a few signs, a dot for everything else (also for commas) |

## SENSE: the radio noticed something but no packet came out (`listen`)

`t_us`, `freq_hz`, `sf`, `bw_hz`, `sync`, `iq`, `event`.

| Event | Meaning |
|---|---|
| `preamble_only` | a LoRa preamble with this SF and bandwidth, but no header followed within 40 symbols: another sync word, a signal too weak to continue, or noise. A packet with a very long preamble can give this line and then a `HEAR` line |
| `header_error` | preamble and sync word matched, the header did not pass its own check |

## LISTEN: progress of a `listen` command

One text column. `start` (settings and duration), one `step` line per sync word and chirp direction
tried, with the counts `packets`, `crc_fail`, `preamble_only`, `header_error`, then `end` with the
totals and `found_sync`, `found_iq` (the first combination that gave a packet, or `none`). `stopped`
if you typed `stop`.

## Files of `tools/pen.py`

`PEN_TX.csv`, `PEN_RX.csv`, `PEN_HIT.csv`, `PEN_DELAY.csv` and the pen's own `raw.log` are described
in `WAVESHARE.md`. They come from the PC, not from a board, so they have no `node` and no `t_us`.

## HELLO, PLAN, RUN, SHADOW, BOOT, ERR, NOTE

- `HELLO`: `from`, `rtt_ms`, `rssi_dbm`, `snr_db` (answer as heard here), `peer_rssi_dbm`,
  `peer_snr_db` (your hello as heard there). `HELLO,none` (nobody answered) is only in `raw.log`.
- `PLAN`: `slot`, `sf`, `bw_hz`, `cr`, `pwr_dbm`, `len`, `toa_ms`, `period_ms`, `slot_s`; the `total` line is only in `raw.log`.
- `RUN`: `start`, `ack`, `join`, `begin`, `end` or `stopped`, then the run number and details. One text column.
- `SHADOW`: per slot what the interferer did: `sf`, `pwr`, `every`, `off_ms`, `sent`. One text column.
- `BOOT`: firmware version, node number, board, radio status. Printed at power-up and by `info`.
- `ERR`: a command was refused, with the reason.
- `NOTE`: what you typed after `!` in the logger. Use it for place, distance, events.
- Lines starting with `#` are messages for people. They are only in `raw.log`.
