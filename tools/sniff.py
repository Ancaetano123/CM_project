#!/usr/bin/env python3
"""
sniff.py - lets a board listen for other people's LoRa packets for hours, without typing.

It only presses the buttons for you: it sends "listen" commands, one after the other, to a logger
(tools/station.py) that is already running. The board never transmits while it listens.

    Window 1:   python tools\\station.py COM5 --site city_sniff
    Window 2:   python tools\\sniff.py                      3 channels x SF7..SF12, 5 minutes each, for 8 hours
                python tools\\sniff.py --hours 2 --dwell 120
                python tools\\sniff.py --freqs 868.1 --sfs 7,9,12 --sync 34

Defaults: the three LoRaWAN channels every EU868 device must support (868.1, 868.3, 868.5 MHz, 125 kHz)
and sync word 0x34 (LoRaWAN). Results are the HEAR and SENSE lines in the logger's folder (HEAR.csv).
Ctrl+C ends it and tells the board to stop listening.

Needs firmware 1.2 on the board. While this runs the board hears no hello and no START from our own boards.
The packets you hear belong to other people and their content is encrypted: report how many, on which
setting and how strong, not the bytes.
"""
import argparse
import json
import sys
import time
import urllib.error
import urllib.request


def call(port, path, body=None):
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=body.encode() if body is not None else None,
                                 method="POST" if body is not None else "GET")
    with urllib.request.urlopen(req, timeout=5) as r:
        return r.read().decode("utf-8", "replace")


def main():
    ap = argparse.ArgumentParser(description="Send 'listen' commands in a loop to a running tools/station.py.")
    ap.add_argument("--freqs", default="868.1,868.3,868.5", help="channels in MHz, comma separated (default: 868.1,868.3,868.5)")
    ap.add_argument("--sfs", default="7,8,9,10,11,12", help="spreading factors, comma separated (default: 7 to 12)")
    ap.add_argument("--sync", default="34", help="sync word in hex (default 34 = LoRaWAN; 12 = private networks like ours)")
    ap.add_argument("--bw", type=int, default=125, choices=[125, 250, 500], help="bandwidth in kHz (default 125)")
    ap.add_argument("--dwell", type=int, default=300, help="seconds on each setting (default 300, 10 to 3600)")
    ap.add_argument("--hours", type=float, default=8.0, help="stop after this many hours (default 8)")
    ap.add_argument("--web-port", type=int, default=8080, dest="port", help="port of the logger's live page (default 8080)")
    a = ap.parse_args()
    try:
        freqs = [float(x) for x in a.freqs.split(",") if x.strip()]
        sfs = [int(x) for x in a.sfs.split(",") if x.strip()]
        int(a.sync, 16)
    except ValueError:
        sys.exit("--freqs, --sfs and --sync must be numbers, for example --freqs 868.1,868.3 --sfs 7,9 --sync 34")
    if not freqs or not sfs or any(not 863.1 <= f <= 869.9 for f in freqs) or any(not 7 <= s <= 12 for s in sfs):
        sys.exit("channels must lie between 863.1 and 869.9 MHz, spreading factors between 7 and 12")
    if not 10 <= a.dwell <= 3600 or a.hours <= 0:
        sys.exit("--dwell must be 10 to 3600 seconds, --hours above 0")
    try:
        info = json.loads(call(a.port, "/info"))
    except (urllib.error.URLError, OSError, ValueError):
        sys.exit(f"No logger answers on port {a.port}. Start it first in another window:\n    python tools\\station.py COM5 --site city_sniff")
    plan = [(f, s) for f in freqs for s in sfs]
    lap = len(plan) * (a.dwell + 3) / 60.0
    print(f"[sniff] logger found: {info}")
    print(f"[sniff] {len(plan)} settings, {a.dwell} s each: one round takes {lap:.0f} min. Running for {a.hours:g} h. Ctrl+C ends.")
    end = time.time() + a.hours * 3600
    call(a.port, "/cmd", f"! sniff start: freqs={a.freqs} sfs={a.sfs} sync=0x{a.sync} bw={a.bw} dwell={a.dwell}s")
    call(a.port, "/cmd", "stop")                                   # in case an older listen is still running
    time.sleep(2)
    done = 0
    try:
        while time.time() < end:
            for f, s in plan:
                left = end - time.time()
                if left < 10:
                    break
                t = int(min(a.dwell, left))
                call(a.port, "/cmd", f"listen freq={f:g} sf={s} bw={a.bw} sync={a.sync} time={t}")
                done += 1
                print(f"   {time.strftime('%H:%M:%S')}  listening on {f:g} MHz, SF{s}, for {t} s   (setting {done})")
                time.sleep(t + 3)                                  # the board prints LISTEN,end, then the next one
    except KeyboardInterrupt:
        print("\n[sniff] stopping")
    except (urllib.error.URLError, OSError):
        print("\n[sniff] the logger no longer answers: was its window closed?")
        return 1
    try:
        call(a.port, "/cmd", "stop")
        call(a.port, "/cmd", f"! sniff end after {done} settings")
    except (urllib.error.URLError, OSError):
        pass
    print(f"[sniff] done: {done} settings. Count the HEAR lines in the logger's folder (HEAR.csv).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
