Desk tests by António, 10 Dec 2026, firmware v1.1
Boards: Heltec V4.3 = node 1 (laptop, COM5), Nesso N1 = node 3 (COM6). Raw serial logs (pio device monitor + log2file).

1) 2026-12-10_v1.1_hello-only_heltec.log
   Heltec: first "hello" only. Nesso next to the laptop: Heltec hears Nesso at -26 dBm, Nesso hears Heltec at -7 dBm.

2) 2026-12-10_v1.1_run7425_nesso-on-usb-near_nesso_RX.log
   Run 7425, Nesso RECEIVES. Nesso on USB, next to the Heltec.
   "run sf=7-9 n=20 to=3" typed on the Heltec. 60/60 received, 0 CRC errors. RSSI -3 to -18 dBm (too close).

3) 2026-12-10_v1.1_run7425-TX-nesso-on-usb_run7426-RX-nesso-on-battery-far_heltec.log
   Heltec side of two runs:
   - Run 7425: Heltec TRANSMITS (same run as file 2).
   - Run 7426: Nesso on battery in another room, "run sf=7-9 n=20 to=3 rev=1",
     so the Nesso transmits and the Heltec receives. 60/60, 0 CRC errors, RSSI about -51 to -65 dBm, SNR about 11-13 dB.
     Far spot: Heltec + laptop in the bedroom, Nesso in the kitchen (same home). Distance: ~? m, walls in between: ?
