#!/usr/bin/env python3
"""Driver for the Waveshare USB-TO-LoRa-HF (B) pens.

    python pen.py --list                      list the serial ports
    python pen.py COM7 setup                  set the pen up and show everything it answers
    python pen.py COM7 recv --site spotA      receive numbered messages and count them
    python pen.py COM7 send --site spotA      send 20 numbered messages (start "recv" on the other pen first)
    python pen.py COM7 chat                   type text to the other pen (demo)
    python pen.py COM7 hit                    interferer: transmit on top of the packets of a running Heltec sweep
    python pen.py COM7 delay                  measure the pen's transmit delay with a board in "listen" (for "hit")
    python pen.py COM7 at AT+HELP             send AT commands and show the answers

Every command first sets the pen up through its AT commands: power 10 dBm, spreading factor,
bandwidth, coding rate, channel, transparent ("stream") mode. Use the same --sf, --bw and --ch on
both pens. If the pen does not answer the AT commands, nothing is transmitted.

Rules built in:
  - power 10 dBm by default and never above 14 dBm (the factory setting of the pen is 22 dBm),
  - channels 16, 17 and 18 only (866, 867 and 868 MHz),
  - 1 % duty cycle: after a message the next one waits 100 times the airtime of the first.
    The airtime is an estimate: the pen adds bytes of its own that are not documented, so 16
    extra bytes are assumed. Once "listen" or "delay" has shown the real number, give it with --overhead.

"hit" and "delay" read the logs that tools/station.py writes for the boards on this PC (every
logger folder under logs/, also ones started later). Start both programs from the project folder.

Everything is saved under logs/ (see docs/WAVESHARE.md for the experiments and the file columns).
NOT TESTED ON A REAL PEN when it was written (13 December 2026): the first "setup" shows whether
the pen answers as assumed.

Needs Python 3.9 or newer and pyserial (python -m pip install pyserial).
"""
import argparse
import datetime as dt
import math
import os
import random
import re
import sys
import threading
import time

BAUD = 115200
OVERHEAD_GUESS = 16          # bytes the pen may add to each message on the air (not documented); --overhead replaces it
DUTY = 0.01                  # 1 % in 865 to 868.6 MHz (ERC Recommendation 70-03, Annex 1, bands h1.4 and h1.5)
CHANNELS = {16: 866.0, 17: 867.0, 18: 868.0}   # MHz = 850 + channel (18 = 868 MHz is in the vendor's wiki, the rest follows from its range)
FRAME = re.compile(rb"\$([A-Z]),([^*]*)\*([0-9A-Fa-f]{2})")
LINE_DELAY_S = 0.003         # assumed time from a radio event on a board to the logger's time stamp of its line


def now_text(t=None):
    return dt.datetime.fromtimestamp(time.time() if t is None else t).isoformat(timespec="milliseconds")


def toa_ms(sf, bw_hz, cr, length, preamble=8):
    """Time on air of a LoRa packet in ms (same formula as firmware/src/lora_math.h)."""
    t_sym = (2 ** sf) / bw_hz * 1000.0
    ldro = 2 if t_sym >= 16.0 else 0
    bits = max(8 * length + 16 - 4 * sf + 8 + 20, 0)
    return (preamble + 4.25 + 8 + math.ceil(bits / (4 * (sf - ldro))) * cr) * t_sym


def checksum(body):
    c = 0
    for b in body:
        c ^= b
    return c


def build(kind, fields, length=0):
    """One message: $K,field,field,...,filler*CS and a line feed. Padded with filler up to `length` bytes."""
    body = (kind + "," + ",".join(str(f) for f in fields) + ",").encode("ascii", "replace")
    pad = length - (len(body) + 5)
    if pad > 0:
        body += (b"abcdefghijklmnopqrstuvwxyz" * (pad // 26 + 1))[:pad]
    return b"$" + body + b"*%02X\n" % checksum(body)


def printable(data):
    return "".join(chr(b) if 32 <= b < 127 and b != 44 else "." for b in data)


class Log:
    """The output folder: raw.log with every byte in both directions, and the CSV files."""

    def __init__(self, out_root, mode, site):
        stamp = dt.datetime.now().strftime("%Y%m%d_%H%M%S")
        self.site = site
        self.folder = os.path.join(out_root, f"{stamp}_pen_{mode}" + (f"_{site}" if site else ""))
        os.makedirs(self.folder, exist_ok=True)
        self.raw = open(os.path.join(self.folder, "raw.log"), "w", encoding="utf-8", newline="\n")
        self.raw.write("pc_time,dir,hex,text\n")
        self.files = {}
        self.lock = threading.Lock()
        print(f"[pen] saving to {self.folder}")

    def bytes(self, direction, data, t=None):
        with self.lock:
            self.raw.write(f"{now_text(t)},{direction},{data.hex().upper()},{printable(data)}\n")
            self.raw.flush()

    def note(self, text):
        with self.lock:
            self.raw.write(f"{now_text()},#,,{text.replace(',', ';')}\n")
            self.raw.flush()

    def row(self, name, header, values):
        with self.lock:
            if name not in self.files:
                f = open(os.path.join(self.folder, name + ".csv"), "w", encoding="utf-8", newline="\n")
                f.write(header + "\n")
                self.files[name] = f
            self.files[name].write(",".join(str(v) for v in values) + "\n")
            self.files[name].flush()

    def close(self):
        with self.lock:
            for f in list(self.files.values()) + [self.raw]:
                f.close()


class Pen:
    def __init__(self, a, log):
        import serial
        self.a = a
        self.log = log
        self.ser = serial.Serial()
        self.ser.port = a.port
        self.ser.baudrate = BAUD
        self.ser.timeout = 0.02
        self.ser.dtr = a.dtr            # left low unless --dtr is given, as in the vendor's own terminal set-up
        self.ser.rts = a.dtr
        try:
            self.ser.open()
        except serial.SerialException as e:
            sys.exit(f"Cannot open {a.port}: {e}\nClose any other program that uses the port (SSCOM, a second pen.py).")
        self.next_tx = 0.0              # duty cycle: earliest moment of the next message (PC clock)

    # ---- low level ------------------------------------------------------------------------------
    def write(self, data):
        t = time.time()
        self.ser.write(data)
        self.ser.flush()
        self.log.bytes(">", data, t)
        return t

    def read_for(self, seconds):
        """Everything that arrives within `seconds` (keeps reading while bytes are still coming)."""
        end = time.time() + seconds
        buf = b""
        while time.time() < end:
            chunk = self.ser.read(256)
            if chunk:
                buf += chunk
                end = max(end, time.time() + 0.08)
        if buf:
            self.log.bytes("<", buf)
        return buf

    def command(self, text, wait=0.4, show=True):
        self.write(text.encode("ascii") + b"\r\n")
        answer = self.read_for(wait)
        if show:
            shown = answer.decode("ascii", "replace").strip().replace("\r", "").replace("\n", " | ")
            print(f"   {text:<12} -> {shown if shown else '(no answer)'}")
        return answer

    # ---- set-up through the AT commands ---------------------------------------------------------
    def configure(self, extra=(), verbose=True):
        """Puts the pen into AT mode, sets it up, leaves AT mode. False if the pen did not cooperate."""
        a = self.a
        if a.no_setup:
            print("[pen] --no-setup: the pen is used as it is. Its power and settings are YOUR responsibility.")
            return True
        print(f"[pen] setting up {a.port}: {a.pwr} dBm, SF{a.sf}, {a.bw} kHz, coding rate 4/{a.cr}, channel {a.ch} ({CHANNELS[a.ch]:.1f} MHz)")
        self.ser.reset_input_buffer()
        first = self.command("+++", 0.6, verbose)
        version = self.command("AT+VER", 0.5, verbose)
        if not first and not version:
            print("[pen] The pen did not answer. Nothing was changed and nothing will be sent.\n"
                  "      Check: is this the pen's port (python tools/pen.py --list)? Is another program using it?\n"
                  "      If the port is right, try again with --dtr. If it still stays silent, keep the raw.log of this\n"
                  "      session (folder above): it shows what was sent and that nothing came back.")
            return False
        wanted = [f"AT+PWR={a.pwr}", f"AT+SF={a.sf}", f"AT+BW={ {125: 0, 250: 1, 500: 2}[a.bw] }", f"AT+CR={a.cr - 4}",
                  f"AT+TXCH={a.ch}", f"AT+RXCH={a.ch}", "AT+MODE=1", f"AT+RSSI={1 if a.rssi else 0}"]
        refused = []
        for cmd in wanted + list(extra):
            cmd = cmd.replace(" ", "")
            answer = self.command(cmd, 0.4, verbose).upper()
            if b"ERR" in answer or b"FAIL" in answer or b"INVALID" in answer:
                refused.append(cmd)
        self.command("AT+EXIT", 0.6, verbose)
        if refused:
            print(f"[pen] The pen refused: {', '.join(refused)}. Nothing will be sent. The raw.log of this session (folder above) has the pen's exact answers.")
            return False
        self.log.note(f"configured pwr={a.pwr} sf={a.sf} bw={a.bw} cr={a.cr} ch={a.ch} rssi={1 if a.rssi else 0} overhead={a.overhead}")
        time.sleep(0.3)
        self.ser.reset_input_buffer()
        return True

    # ---- sending with the duty cycle ---------------------------------------------------------------
    def airtime_s(self, length):
        return toa_ms(self.a.sf, self.a.bw * 1000, self.a.cr, length + self.a.overhead) / 1000.0

    def min_period_s(self, length):
        return self.airtime_s(length) / DUTY

    def send(self, data, when=None):
        """Writes one message at PC time `when` (or now). Returns the time of the write, or None if the duty cycle forbids it."""
        when = time.time() if when is None else when
        if when < self.next_tx - 1e-3:
            return None
        while True:
            left = when - time.time()
            if left <= 0:
                break
            if left > 0.004:
                time.sleep(left - 0.003)
        t = self.write(data)
        self.next_tx = t + self.min_period_s(len(data))
        return t


# =====================================================================================================
# commands
# =====================================================================================================
def cmd_setup(pen, a):
    ok = pen.configure(extra=[], verbose=True)
    if ok and not a.no_setup:
        print("[pen] what the pen says about itself (AT+HELP), for the record:")
        pen.command("+++", 0.6, False)
        text = pen.command("AT+HELP", 1.5, False).decode("ascii", "replace")
        print("   " + text.strip().replace("\r", "").replace("\n", "\n   ") if text.strip() else "   (no answer to AT+HELP)")
        pen.command("AT+EXIT", 0.6, False)
        print("[pen] done. If every line above shows an answer without an error, the pen is ready.")
    return 0 if ok else 2


def cmd_at(pen, a):
    pen.command("+++", 0.6)
    for c in a.commands:
        pen.command(c, 1.5)
    pen.command("AT+EXIT", 0.6)
    return 0


def cmd_send(pen, a):
    if not pen.configure():
        return 2
    n = a.n or 20
    length = max(a.len, 20)
    need = pen.min_period_s(length)
    period = max(float(a.period), math.ceil(need * 10) / 10.0)
    run = "%04X" % random.randrange(0x10000)
    print(f"[pen] run {run}: {n} messages of {length} bytes, one every {period:.1f} s, about {n * period / 60:.1f} min")
    print(f"      (1 % duty cycle: a message of this size is about {pen.airtime_s(length) * 1000:.0f} ms on air at SF{a.sf}, so at least {need:.1f} s apart)")
    pen.log.note(f"send run={run} n={n} len={length} period_s={period}")
    time.sleep(1.0)
    t0 = time.time() + 0.5
    for seq in range(n):
        msg = build("W", [run, "%03d" % (seq % 1000), "%03d" % (n % 1000)], length)
        t = pen.send(msg, max(t0 + seq * period, pen.next_tx))     # never skipped: a message that is not sent would count as lost
        pen.log.row("PEN_TX", "pc_time,site,kind,run,seq,n,len,sf,bw_hz,ch", [now_text(t), a.site, "W", run, seq, n, len(msg), a.sf, a.bw * 1000, a.ch])
        print(f"   {now_text(t)[11:]}  sent {seq + 1}/{n}")
        back = pen.read_for(0.05)                       # the pen should stay silent; show it if it does not
        if back:
            print(f"   (the pen said: {printable(back)})")
    print(f"[pen] run {run} done: {n} messages sent. Now look at the receiver's count.")
    return 0


class Tally:
    """Counts the numbered messages of each run on the receiving side."""

    def __init__(self):
        self.runs = {}

    def add(self, run, seq, n):
        r = self.runs.setdefault(run, {"n": n, "seen": set(), "done": False})
        r["n"] = n
        new = seq not in r["seen"]
        r["seen"].add(seq)
        return r, new

    def line(self, run, final=True):
        """Messages are numbered 1..n here, as on the screen (the seq column in the files starts at 0)."""
        r = self.runs[run]
        got = len(r["seen"])
        upto = r["n"] if final else min(max(r["seen"]) + 1, r["n"])
        missing = [str(i + 1) for i in range(upto) if i not in r["seen"]]
        return f"run {run}: {got} of {r['n']} received" + (f", missing: no. {' '.join(missing)}" if missing else "")


def handle_burst(pen, a, burst, t_first, tally, quiet=False):
    """One burst = what the pen printed without a pause: normally one received packet (plus its RSSI byte)."""
    spans = []
    for m in FRAME.finditer(burst):
        kind = m.group(1).decode()
        body = m.group(0)[1:m.group(0).rindex(b"*")]
        ok = checksum(body) == int(m.group(3), 16)
        fields = m.group(2).decode("ascii", "replace").split(",")
        spans.append((m.start(), m.end()))
        rest = burst[m.end():]
        if rest[:1] == b"\n":
            rest = rest[1:]
        nxt = rest.find(b"$")
        extra = rest if nxt < 0 else rest[:nxt]
        run, seq, n = "", -1, 0
        if kind in "WJ" and len(fields) >= 3:
            try:
                run, seq, n = fields[0], int(fields[1]), int(fields[2])
            except ValueError:
                ok = False
        pen.log.row("PEN_RX", "pc_time,site,kind,run,seq,n,ok,len,extra_hex,sf,bw_hz,ch",
                    [now_text(t_first), a.site, kind, run, seq, n, 1 if ok else 0, len(m.group(0)) + 1, extra.hex().upper(), a.sf, a.bw * 1000, a.ch])
        if kind == "W" and ok and tally is not None:
            r, new = tally.add(run, seq, n)
            if not quiet:
                print(f"   {now_text(t_first)[11:]}  message {seq + 1}/{n} of run {run}" + (f"  extra bytes: {extra.hex().upper()}" if extra else "")
                      + ("" if new else "  (again)"))
            if seq == n - 1 and not r["done"]:
                r["done"] = True
                print(f"[pen] {tally.line(run)}  <- final")
        elif kind == "C" and ok:
            print(f"   {now_text(t_first)[11:]}  other pen: {','.join(fields).rstrip(',')}")
        elif not quiet:
            print(f"   {now_text(t_first)[11:]}  {'damaged ' if not ok else ''}message kind {kind}: {printable(m.group(0))}")
    if not spans and not quiet:
        print(f"   {now_text(t_first)[11:]}  {len(burst)} bytes that are not one of our messages: {printable(burst)}")


def receive_loop(pen, a, tally, stop, until=None, quiet=False):
    burst, t_first, t_last = b"", 0.0, 0.0
    while not stop.is_set() and (until is None or time.time() < until):
        chunk = pen.ser.read(pen.ser.in_waiting or 1)   # returns as soon as something is there: sharp time stamps
        now = time.time()
        if chunk:
            if not burst:
                t_first = now
            burst += chunk
            t_last = now
        elif burst and now - t_last > 0.15:             # 150 ms of silence: the packet is complete
            pen.log.bytes("<", burst, t_first)
            handle_burst(pen, a, burst, t_first, tally, quiet)
            burst = b""


def cmd_recv(pen, a):
    if not pen.configure():
        return 2
    tally = Tally()
    stop = threading.Event()
    until = time.time() + a.minutes * 60 if a.minutes > 0 else None
    print("[pen] receiving" + (f" for {a.minutes:g} min" if until else "") + ". Start 'send' on the other pen. Ctrl+C ends and prints the count.")
    try:
        receive_loop(pen, a, tally, stop, until)
    except KeyboardInterrupt:
        pass
    print("\n[pen] result:")
    if not tally.runs:
        print("   no numbered message arrived")
    for run in tally.runs:
        print("   " + tally.line(run))
        pen.log.note("result " + tally.line(run))
    return 0


def cmd_chat(pen, a):
    if not pen.configure():
        return 2
    stop = threading.Event()
    threading.Thread(target=receive_loop, args=(pen, a, None, stop), daemon=True).start()
    print("[pen] chat: type a line and press Enter. The duty cycle makes you wait between lines. Ctrl+C ends.")
    try:
        while True:
            text = input().strip().replace("*", " ").replace("$", " ")[:60]
            if not text:
                continue
            msg = build("C", [text])
            wait = pen.next_tx - time.time()
            if wait > 0:
                print(f"   (waiting {wait:.0f} s for the duty cycle)")
            t = pen.send(msg, max(time.time(), pen.next_tx))
            pen.log.row("PEN_TX", "pc_time,site,kind,run,seq,n,len,sf,bw_hz,ch", [now_text(t), a.site, "C", "", "", "", len(msg), a.sf, a.bw * 1000, a.ch])
            print(f"   {now_text(t)[11:]}  me: {text}")
    except (KeyboardInterrupt, EOFError):
        pass
    stop.set()
    time.sleep(0.2)
    return 0


STATION_DIR = re.compile(r"^\d{8}_\d{6}_node\d+")      # the folders that tools/station.py makes


class Tail:
    """Hands out the complete new lines of a log that another program is still writing."""

    def __init__(self, path, from_start=False):
        self.f = open(path, "r", encoding="utf-8", errors="replace", newline="")
        if not from_start:
            self.f.seek(0, os.SEEK_END)
        self.partial = ""

    def lines(self):
        out = []
        while True:
            chunk = self.f.readline()
            if not chunk:
                return out
            self.partial += chunk
            if self.partial.endswith("\n"):
                out.append(self.partial.strip())
                self.partial = ""


class Watch:
    """The logs that tools/station.py writes on this PC: every logger folder under --out, also the
    ones that appear later, or only the one given with --follow."""

    def __init__(self, a):
        self.root, self.fixed, self.tails = a.out, bool(a.follow), {}
        self.hot = None                 # the log that matters right now: read on every call
        self.last_scan = self.last_slow = 0.0
        if a.follow:
            path = os.path.join(a.follow, "raw.log") if os.path.isdir(a.follow) else a.follow
            if not os.path.isfile(path):
                sys.exit(f"--follow: there is no log at {path}")
            self.tails[path] = Tail(path)
            print(f"[pen] following {path}")
            return
        self.scan(first=True)
        where = os.path.abspath(self.root)
        if self.tails:
            print(f"[pen] watching the {len(self.tails)} logger folder(s) under {where}, and new ones")
        else:
            print(f"[pen] no logger folder under {where} yet. Start tools/station.py for the board from this same folder.")

    def scan(self, first=False):
        self.last_scan = time.time()
        try:
            names = sorted(os.listdir(self.root))
        except OSError:
            return
        for d in names:
            path = os.path.join(self.root, d, "raw.log")
            if STATION_DIR.match(d) and path not in self.tails and os.path.isfile(path):
                self.tails[path] = Tail(path, from_start=not first)     # old logs: only what comes from now on
                if not first:
                    print(f"   new logger folder: {d}")

    def poll(self):
        """New lines as (path, line). The hot log is read on every call, the others five times a second."""
        now = time.time()
        if not self.fixed and now - self.last_scan > 1.0:
            self.scan()
        slow = now - self.last_slow > 0.2
        if slow:
            self.last_slow = now
        out = []
        for path, tail in self.tails.items():
            if slow or path == self.hot:
                out += [(path, line) for line in tail.lines()]
        return out


def folder_name(path):
    return os.path.basename(os.path.dirname(os.path.abspath(path)))


def cmd_hit(pen, a):
    """Reads the log that tools/station.py writes for the TRANSMITTING board and sends a pen message
    on top of every `--every`-th test packet. The moment of each packet is predicted from the ones before."""
    watch = Watch(a)
    if not pen.configure():
        return 2
    print(f"[pen] waiting for a sweep ('run ...' typed on the transmitting board). Hitting 1 packet in {a.every}. Ctrl+C ends.\n"
          f"      The pen's transmission is aimed {a.offset_ms:+d} ms from the start of the test packet, taking the pen's delay as {a.delay_ms} ms"
          + (" (not measured: see 'delay')." if a.delay_ms == 0 else "."))
    pen.log.note(f"hit every={a.every} offset_ms={a.offset_ms} delay_ms={a.delay_ms}")
    key, prev_seq, prev_t, period, n_planned, hits, skipped, told = None, None, None, None, {}, 0, 0, set()
    try:
        while True:
            got = watch.poll()
            if not got:
                time.sleep(0.002)
                continue
            for path, line in got:
                p = line.split(",")
                if len(p) >= 8 and p[1] == "RUN" and p[2] == "begin":             # ...,RUN,begin,<run>,sweep,transmit,slots=3,n=20,...
                    if p[5] == "transmit":
                        for item in p[6:]:
                            if item.startswith("n=") and item[2:].isdigit():
                                n_planned[p[3]] = int(item[2:])
                        watch.hot = path
                        print(f"   run {p[3]} begins ({p[4]}). Its transmitter is the board in {folder_name(path)}")
                    elif (p[3], path) not in told:
                        told.add((p[3], path))
                        print(f"   run {p[3]}: the board in {folder_name(path)} does not transmit ({p[5]}). The pen needs the log of the board that transmits, on this PC.")
                    continue
                if len(p) < 14 or p[1] != "TX" or p[5] != "data":
                    continue
                try:
                    stamp = dt.datetime.fromisoformat(p[0]).timestamp()
                    t_us, run, slot, seq, sf, bw = int(p[2]), p[3], int(p[4]), int(p[6]), int(p[7]), int(p[8])
                    cr, length, toa_meas = int(p[9]), int(p[11]), int(p[12])
                except ValueError:
                    continue
                watch.hot = path
                if (run, slot) != key:                                            # a new setting: learn its rhythm again
                    key, prev_seq, prev_t, period = (run, slot), None, None, None
                    print(f"   run {run} slot {slot}: SF{sf}, {bw // 1000} kHz, packets of {length} bytes ({toa_meas / 1000:.0f} ms on air)")
                if prev_seq is not None and seq > prev_seq:
                    period = (t_us - prev_t) / (seq - prev_seq) / 1e6
                prev_seq, prev_t = seq, t_us
                nxt = seq + 1
                if period is None or nxt % a.every != a.every - 1:
                    continue
                if run in n_planned and nxt >= n_planned[run]:
                    continue                                                      # that was the last packet of this setting
                # The line was printed when the packet ended. Its start, on the PC clock:
                start_this = stamp - toa_meas / 1e6 - LINE_DELAY_S
                planned = start_this + period + (a.offset_ms - a.delay_ms) / 1000.0     # when to hand the bytes to the pen
                target_ms = toa_ms(sf, bw, cr, length)
                if a.len > 0:
                    size = a.len
                else:                                                             # long enough to cover the whole test packet
                    size = 24
                    while size < 200 and toa_ms(a.sf, a.bw * 1000, a.cr, size) < target_ms + 30 + max(0, -a.offset_ms):
                        size += 4
                msg = build("J", ["%04X" % (int(run) & 0xFFFF if run.isdigit() else 0), "%03d" % (nxt % 1000), "%03d" % (slot % 1000)], size)
                if planned < time.time() + 0.004:
                    skipped += 1
                    print(f"   packet {nxt}: too late to hit it")
                    continue
                t = pen.send(msg, planned)
                if t is None:
                    skipped += 1
                    print(f"   packet {nxt}: left alone (the pen's own duty cycle: next message allowed in {pen.next_tx - time.time():.1f} s)")
                    continue
                hits += 1
                pen.log.row("PEN_HIT", "pc_time,site,run,slot,seq,len,sf,bw_hz,ch,planned_start,offset_ms,delay_ms,late_ms,period_s",
                            [now_text(t), a.site, run, slot, nxt, len(msg), a.sf, a.bw * 1000, a.ch, now_text(start_this + period), a.offset_ms,
                             a.delay_ms, "%.1f" % ((t - planned) * 1000), "%.4f" % period])
                print(f"   {now_text(t)[11:]}  hit packet {nxt} of slot {slot} ({len(msg)} bytes, written {(t - planned) * 1000:+.1f} ms from plan)")
    except KeyboardInterrupt:
        pass
    print(f"\n[pen] {hits} packets hit, {skipped} left alone. The list is in PEN_HIT.csv.")
    return 0


def cmd_delay(pen, a):
    """How long does the pen take from getting the bytes to transmitting? A board in "listen" (firmware 1.2)
    hears the pen and its logger on this PC stamps the HEAR line. Stamp, minus time on air, minus the write."""
    watch = Watch(a)
    if not pen.configure():
        return 2
    n = a.n or 6
    length = max(a.len, 20)
    period = max(float(a.period), math.ceil(pen.min_period_s(length) * 10) / 10.0)
    run = "%04X" % random.randrange(0x10000)
    print(f"[pen] {n} messages, one every {period:.1f} s. A board must be in 'listen' on {CHANNELS[a.ch]:.1f} MHz, SF{a.sf}, {a.bw} kHz,\n"
          f"      with the sync word that test 2 found, and its logger (tools/station.py) must run on this PC.")
    pen.log.note(f"delay run={run} n={n} len={length} period_s={period}")
    delays, added = [], []
    t0 = time.time() + 1.5
    for seq in range(n):
        msg = build("W", [run, "%03d" % seq, "%03d" % n], length)
        while time.time() < t0 + seq * period - 0.3:
            watch.poll()                                                          # lines from before this message do not count
            time.sleep(0.05)
        watch.poll()
        t = pen.send(msg, max(t0 + seq * period, pen.next_tx))
        pen.log.row("PEN_TX", "pc_time,site,kind,run,seq,n,len,sf,bw_hz,ch", [now_text(t), a.site, "W", run, seq, n, len(msg), a.sf, a.bw * 1000, a.ch])
        mark = msg[:12].hex().upper()                                             # "$W,<run>,<seq>," as the board prints it
        best = None
        while time.time() < t + 2.5 and (best is None or not best[1]):
            for path, line in watch.poll():
                p = line.split(",")
                if len(p) < 15 or p[1] != "HEAR":
                    continue
                watch.hot = path
                ours = mark in p[13]
                if best is None or (ours and not best[1]):
                    best = (p, ours)
            time.sleep(0.002)
        if best is None:
            print(f"   message {seq + 1}/{n}: no HEAR line from a board")
            continue
        p, ours = best
        try:
            after = dt.datetime.fromisoformat(p[0]).timestamp() - t
            heard_len = int(p[8])
            air = toa_ms(int(p[4]), int(p[5]), a.cr, heard_len) / 1000.0
        except ValueError:
            continue
        delay = after - air - LINE_DELAY_S
        delays.append(delay * 1000)
        if ours:
            added.append(heard_len - len(msg))
        pen.log.row("PEN_DELAY", "pc_time,site,run,seq,len_sent,len_heard,recognised,sf,bw_hz,ch,heard_after_ms,airtime_ms,delay_ms",
                    [now_text(t), a.site, run, seq, len(msg), heard_len, 1 if ours else 0, a.sf, a.bw * 1000, a.ch,
                     "%.1f" % (after * 1000), "%.1f" % (air * 1000), "%.1f" % (delay * 1000)])
        print(f"   message {seq + 1}/{n}: HEAR line {after * 1000:.0f} ms after the write, packet of {heard_len} bytes ({air * 1000:.0f} ms on air)"
              f" -> delay {delay * 1000:.0f} ms" + ("" if ours else "  (our text was not found in it)"))
    if not delays:
        print("[pen] no message was heard. Is 'listen' running (same frequency, SF, bandwidth, the sync word of test 2)?\n"
              "      Is that board's logger running on this PC, started from this same folder?")
        return 0
    delays.sort()
    mid = delays[len(delays) // 2] if len(delays) % 2 else (delays[len(delays) // 2 - 1] + delays[len(delays) // 2]) / 2
    text = f"pen delay, bytes handed over to start of transmission: median {mid:.0f} ms ({delays[0]:.0f} to {delays[-1]:.0f} ms, {len(delays)} of {n} messages heard)"
    print(f"[pen] {text}")
    pen.log.note(text)
    if added and min(added) == max(added):
        print(f"      On the air the pen's packet is {added[0]} bytes longer than the message it was given"
              + (f" (assumed for the duty cycle: {a.overhead}).\n      That is more than assumed: add --overhead {added[0]} to every pen.py command from now on." if added[0] > a.overhead
                 else f" (assumed for the duty cycle: {a.overhead}, so the pacing is on the safe side)."))
        pen.log.note(f"the pen adds {added[0]} bytes on the air")
    print(f"      For test 4:  hit --delay-ms {max(0, round(mid)):d}   (the pen then starts together with the test packet)\n"
          f"      Good to a few ms only: {LINE_DELAY_S * 1000:.0f} ms are assumed for the board's USB link, 8 symbols for the pen's preamble.")
    return 0


def list_ports():
    from serial.tools import list_ports as lp
    ports = list(lp.comports())
    if not ports:
        print("No serial ports found. Is the pen plugged in?")
    for p in ports:
        print(f"{p.device:10s} {p.description}")
    print("The pen is the port that appears when you plug it in. The Heltec and the Nesso are other ports.")


def main():
    ap = argparse.ArgumentParser(description="Driver for the Waveshare USB-TO-LoRa-HF (B) pens (see docs/WAVESHARE.md).")
    ap.add_argument("port", nargs="?", help="serial port of the pen, for example COM7")
    ap.add_argument("command", nargs="?", choices=["setup", "send", "recv", "chat", "hit", "delay", "at"])
    ap.add_argument("commands", nargs="*", help="for 'at': the AT commands to send")
    ap.add_argument("--list", action="store_true", help="list the serial ports")
    ap.add_argument("--sf", type=int, default=7, choices=range(7, 13), metavar="7..12", help="spreading factor (default 7)")
    ap.add_argument("--bw", type=int, default=125, choices=[125, 250, 500], help="bandwidth in kHz (default 125)")
    ap.add_argument("--cr", type=int, default=5, choices=[5, 6, 7, 8], help="coding rate 4/x (default 5)")
    ap.add_argument("--ch", type=int, default=16, choices=sorted(CHANNELS), help="channel: 16 = 866 MHz (default), 17 = 867 MHz, 18 = 868 MHz (the pen's factory channel)")
    ap.add_argument("--pwr", type=int, default=10, choices=range(10, 15), metavar="10..14", help="power in dBm (default 10, the pen's lowest)")
    ap.add_argument("--rssi", type=int, default=1, choices=[0, 1], help="1 = the receiving pen adds its RSSI value to each message (default)")
    ap.add_argument("--site", default="", help="label for the files, for example spotA")
    ap.add_argument("--out", default="logs", help="folder for the logs (default: logs)")
    ap.add_argument("--n", type=int, default=0, help="number of messages (default: send 20, delay 6)")
    ap.add_argument("--period", type=float, default=10.0, help="send: seconds between messages (raised if the duty cycle needs more)")
    ap.add_argument("--len", type=int, default=0, help="message length in bytes (send: default 20; hit: default as long as needed)")
    ap.add_argument("--minutes", type=float, default=0, help="recv: stop after this many minutes (default: until Ctrl+C)")
    ap.add_argument("--follow", default="", help="hit, delay: read only this logger folder (or raw.log); default: every logger folder under --out")
    ap.add_argument("--every", type=int, default=2, help="hit: transmit on every N-th packet (default 2)")
    ap.add_argument("--offset-ms", type=int, default=0, dest="offset_ms", help="hit: start the pen's transmission this many ms after (+) or before (-) the start of the test packet (default 0)")
    ap.add_argument("--delay-ms", type=int, default=0, dest="delay_ms", help="hit: the pen's own delay before it transmits, as measured by 'delay' (default 0 = not measured)")
    ap.add_argument("--overhead", type=int, default=OVERHEAD_GUESS, help="bytes the pen adds to each message on the air, for the duty cycle (default 16, an assumption)")
    ap.add_argument("--no-setup", action="store_true", dest="no_setup", help="do not send the AT set-up (only if you set the pen up by hand)")
    ap.add_argument("--dtr", action="store_true", help="raise the DTR and RTS lines (try this if the pen stays silent)")
    a = ap.parse_args()

    if a.list:
        list_ports()
        return 0
    if not a.port or not a.command:
        ap.print_help()
        return 1
    if a.every < 1:
        sys.exit("--every must be 1 or more")
    if not 0 <= a.delay_ms <= 500 or abs(a.offset_ms) > 2000:
        sys.exit("--delay-ms must be 0 to 500, --offset-ms -2000 to 2000")
    if a.n < 0 or a.n > 999:
        sys.exit("--n must be 1 to 999")
    if not 0 <= a.overhead <= 64:
        sys.exit("--overhead must be 0 to 64 bytes")
    if a.len and (a.len < 20 or a.len > 200):
        sys.exit("--len must be 20 to 200 bytes")
    a.site = re.sub(r"[^A-Za-z0-9_.-]+", "_", a.site.strip())
    try:
        import serial  # noqa: F401
    except ImportError:
        sys.exit("pyserial is missing. Install it with:  python -m pip install pyserial")

    log = Log(a.out, a.command, a.site)
    log.note("pen.py " + " ".join(sys.argv[1:]))
    pen = Pen(a, log)
    code = 3
    try:
        code = {"setup": cmd_setup, "at": cmd_at, "send": cmd_send, "recv": cmd_recv, "chat": cmd_chat, "hit": cmd_hit,
                "delay": cmd_delay}[a.command](pen, a)
    except serial.SerialException as e:
        print(f"\n[pen] the serial port stopped working ({e}). Was the pen unplugged?")
    except KeyboardInterrupt:
        print("\n[pen] stopped")
    finally:
        try:
            pen.ser.close()
        except Exception:
            pass
        log.close()
    return code


if __name__ == "__main__":
    sys.exit(main())
