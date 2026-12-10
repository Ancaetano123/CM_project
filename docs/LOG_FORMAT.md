# Log format

A board prints text lines over USB. The first word is the kind of line. `tools/station.py` writes every
line to `raw.log` with the PC time in front, and one CSV file per kind. Every CSV file starts with
three columns from the logger: `pc_time` (PC clock, ISO format), `node` (number of the board on this
logger), `site` (your `--site` label).

`t_us` is the board's own clock in microseconds since it was switched on. Clocks of two boards are not
related: compare boards through `pc_time` (good to some tens of milliseconds) or through packet numbers.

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
| `ferr_hz` | frequency difference between the two boards |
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
