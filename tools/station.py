#!/usr/bin/env python3
"""Logger for one board of the LoRa test bench.

    python station.py --list                     list the serial ports
    python station.py COM5 --site corridor       log the board on COM5, label the files "corridor"
    python station.py --replay logs/.../raw.log  play a saved log again (no board needed)
    python station.py --replay raw.log --web-port 0 --speed 0   only rebuild the CSV files from a raw.log

What it does:
  1. reads every line the board prints and stamps it with the PC clock,
  2. saves the lines as they are (raw.log) and sorted into one CSV file per kind of line
     (RX.csv, TX.csv, SLOT.csv, PING.csv, ADR.csv, HEAR.csv, ...),
  3. sends what you type to the board (type "help" to see the board's commands),
  4. shows a live page at http://localhost:8080 (one page per logger; use --web-port for a second one).

Lines you type that start with "!" are not sent to the board. They go into the log as notes,
for example:  ! now at position B, door closed

Needs Python 3.9 or newer and pyserial (python -m pip install pyserial).
"""
import argparse
import datetime as dt
import http.server
import json
import os
import queue
import sys
import threading
import time
import webbrowser

HERE = os.path.dirname(os.path.abspath(__file__))

# Column names of every kind of line the firmware prints (see docs/LOG_FORMAT.md).
# Every CSV file starts with three columns added here: pc_time, node, site.
COLUMNS = {
    "RX":    "t_us,run,slot,type,src,cfg,seq,sf,bw_hz,cr,len,rssi_dbm,snr_db,ferr_hz,crc_ok,bit_err,tx_pwr_dbm",
    "TX":    "t_us,run,slot,type,seq,sf,bw_hz,cr,pwr_dbm,len,toa_meas_us,toa_calc_us",
    "SLOT":  "run,slot,role,sf,bw_hz,cr,pwr_dbm,len,n,toa_us,period_us,ok,crc_fail",
    "PING":  "t_us,run,slot,seq,sf,bw_hz,cr,len,toa_us,rtt_us,rssi_dbm,snr_db,peer_rssi_dbm,peer_snr_db,ok",
    "ADR":   "t_us,run,role,seq,sf,event,rssi_dbm,snr_db,peer_rssi_dbm,peer_snr_db,next_sf",
    "HELLO": "from,rtt_ms,rssi_dbm,snr_db,peer_rssi_dbm,peer_snr_db",
    "PLAN":  "slot,sf,bw_hz,cr,pwr_dbm,len,toa_ms,period_ms,slot_s",
    "HEAR":  "t_us,freq_hz,sf,bw_hz,sync,iq,len,rssi_dbm,snr_db,ferr_hz,crc_ok,hex,text",
    "SENSE": "t_us,freq_hz,sf,bw_hz,sync,iq,event",
}
# Kinds of line with a free format: saved with the text after the tag in one column.
FREE_FORM = ("RUN", "SHADOW", "BOOT", "ERR", "NOTE", "LISTEN")


def now_text():
    return dt.datetime.now().isoformat(timespec="milliseconds")


class Session:
    """Owns the output folder and writes raw.log and the CSV files."""

    def __init__(self, out_root, site):
        self.site = site
        self.node = "0"
        self.board = "?"
        self.out_root = out_root
        self.folder = None
        self.files = {}
        self.pending = []          # lines seen before the folder has a name
        self.lock = threading.Lock()

    def _open_folder(self):
        stamp = dt.datetime.now().strftime("%Y%m%d_%H%M%S")
        name = f"{stamp}_node{self.node}" + (f"_{self.site}" if self.site else "")
        self.folder = os.path.join(self.out_root, name)
        os.makedirs(self.folder, exist_ok=True)
        self.files["raw"] = open(os.path.join(self.folder, "raw.log"), "w", encoding="utf-8", newline="\n")
        print(f"[station] saving to {self.folder}")
        for pc_time, line in self.pending:
            self._write(pc_time, line)
        self.pending = []

    def _csv(self, tag, header):
        if tag not in self.files:
            f = open(os.path.join(self.folder, tag + ".csv"), "w", encoding="utf-8", newline="\n")
            f.write("pc_time,node,site," + header + "\n")
            self.files[tag] = f
        return self.files[tag]

    def _write(self, pc_time, line):
        self.files["raw"].write(f"{pc_time},{line}\n")
        self.files["raw"].flush()
        tag, _, rest = line.partition(",")
        prefix = f"{pc_time},{self.node},{self.site},"
        if tag in COLUMNS:
            want = COLUMNS[tag].count(",") + 1
            if rest.count(",") + 1 == want:              # lines such as "HELLO,none" are only kept in raw.log
                f = self._csv(tag, COLUMNS[tag])
                f.write(prefix + rest + "\n")
                f.flush()
        elif tag in FREE_FORM:
            f = self._csv(tag, "text")
            f.write(prefix + '"' + rest.replace('"', "'") + '"\n')
            f.flush()

    def add(self, pc_time, line):
        """Called for every line from the board (and for notes)."""
        with self.lock:
            if line.startswith("BOOT,"):                 # learn who we are talking to
                for part in line.split(","):
                    if part.startswith("id="):
                        self.node = part[3:]
                    if part.startswith("board="):
                        self.board = part[6:]
                if self.folder is None:
                    self.pending.append((pc_time, line))
                    self._open_folder()
                    return
            if self.folder is None:
                self.pending.append((pc_time, line))
                if len(self.pending) > 40:               # no BOOT line came: carry on without the node number
                    self._open_folder()
                return
            self._write(pc_time, line)

    def close(self):
        with self.lock:
            if self.folder is None and self.pending:
                self._open_folder()
            for f in self.files.values():
                f.close()


class Web:
    """Tiny web server: the page, a stream of new lines for it, and a way to send commands."""

    def __init__(self, port, send_command, info):
        self.clients = []
        self.history = []          # recent lines, sent to a page that connects later
        self.lock = threading.Lock()
        web = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_GET(self):
                if self.path in ("/", "/index.html"):
                    with open(os.path.join(HERE, "dashboard.html"), "rb") as f:
                        body = f.read()
                    self.send_response(200)
                    self.send_header("Content-Type", "text/html; charset=utf-8")
                    self.send_header("Content-Length", str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                elif self.path == "/info":
                    body = json.dumps(info()).encode()
                    self.send_response(200)
                    self.send_header("Content-Type", "application/json")
                    self.send_header("Content-Length", str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                elif self.path == "/events":
                    self.send_response(200)
                    self.send_header("Content-Type", "text/event-stream")
                    self.send_header("Cache-Control", "no-cache")
                    self.end_headers()
                    q = queue.Queue()
                    with web.lock:
                        for item in web.history:
                            q.put(item)
                        web.clients.append(q)
                    try:
                        while True:
                            try:
                                item = q.get(timeout=10)
                                self.wfile.write(("data: " + item + "\n\n").encode())
                            except queue.Empty:
                                self.wfile.write(b": keep-alive\n\n")
                            self.wfile.flush()
                    except (BrokenPipeError, ConnectionError, OSError):
                        pass
                    finally:
                        with web.lock:
                            if q in web.clients:
                                web.clients.remove(q)
                else:
                    self.send_error(404)

            def do_POST(self):
                if self.path == "/cmd":
                    n = int(self.headers.get("Content-Length", "0"))
                    text = self.rfile.read(n).decode("utf-8", "replace").strip()
                    send_command(text)
                    self.send_response(204)
                    self.end_headers()
                else:
                    self.send_error(404)

        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler)
        self.server.daemon_threads = True
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def publish(self, pc_time, line):
        item = json.dumps({"t": pc_time, "l": line})
        with self.lock:
            self.history.append(item)
            if len(self.history) > 4000:
                del self.history[:1000]
            for q in self.clients:
                q.put(item)


def list_ports():
    from serial.tools import list_ports as lp
    ports = list(lp.comports())
    if not ports:
        print("No serial ports found. Is the board plugged in?")
    for p in ports:
        print(f"{p.device:10s} {p.description}")


def main():
    ap = argparse.ArgumentParser(description="Logger for one board of the LoRa test bench")
    ap.add_argument("port", nargs="?", help="serial port, for example COM5 or /dev/ttyACM0")
    ap.add_argument("--list", action="store_true", help="list the serial ports and stop")
    ap.add_argument("--site", default="", help="label for this place or set-up; goes into the file names and a CSV column")
    ap.add_argument("--out", default="logs", help="folder for the logs (default: logs)")
    ap.add_argument("--web-port", type=int, default=8080, help="port of the live page (default 8080; 0 = no page)")
    ap.add_argument("--no-browser", action="store_true", help="do not open the live page in the browser")
    ap.add_argument("--dtr", action="store_true", help="raise the DTR and RTS lines like a normal terminal (try this if the board stays silent)")
    ap.add_argument("--replay", help="play a saved raw.log again")
    ap.add_argument("--speed", type=float, default=10.0, help="replay speed (default 10 times faster; 0 = as fast as possible)")
    a = ap.parse_args()

    if a.list:
        list_ports()
        return
    if not a.port and not a.replay:
        ap.error("give a serial port (see --list) or --replay FILE")
    site = "".join(c if (c.isalnum() or c in "-_") else "_" for c in a.site)

    ser = None
    if a.port:
        try:
            import serial
        except ImportError:
            sys.exit("pyserial is missing. Install it with:  python -m pip install pyserial")
        ser = serial.Serial()
        ser.port = a.port
        ser.baudrate = 115200
        ser.timeout = 0.1
        ser.dtr = a.dtr            # on the ESP32's own USB port these two lines can reset the chip,
        ser.rts = a.dtr            # so they stay low unless --dtr is given
        try:
            ser.open()
        except serial.SerialException as e:
            sys.exit(f"Cannot open {a.port}: {e}\nClose the VS Code monitor or any other program that uses the port.")

    session = Session(a.out if not a.replay else os.path.join(a.out, "replay"), site)
    write_lock = threading.Lock()

    def send_command(text):
        text = text.strip()
        if not text:
            return
        if text.startswith("!"):                         # a note for the log, not a command
            stamp = now_text()
            session.add(stamp, "NOTE," + text[1:].strip())
            if web:
                web.publish(stamp, "NOTE," + text[1:].strip())
            return
        if ser:
            with write_lock:
                ser.write((text + "\n").encode())
        else:
            print("[station] replay: commands are not sent anywhere")

    web = None
    if a.web_port:
        try:
            web = Web(a.web_port, send_command, lambda: {"node": session.node, "board": session.board, "site": session.site,
                                                        "replay": bool(a.replay)})
            url = f"http://localhost:{a.web_port}"
            print(f"[station] live page: {url}")
            if not a.no_browser:
                webbrowser.open(url)
        except OSError as e:
            print(f"[station] no live page ({e}). Another logger may use this port: try --web-port 8081")

    def handle(pc_time, line):
        print(f"{pc_time[11:]}  {line}")
        session.add(pc_time, line)
        if web:
            web.publish(pc_time, line)

    stop = threading.Event()

    def read_serial():
        buf = b""
        while not stop.is_set():
            try:
                # Take what is there without waiting for more, so a line is stamped within a few
                # milliseconds of its arrival. (Up to logger version 1.1 this waited up to 0.1 s.)
                data = ser.read(ser.in_waiting or 1)
            except Exception as e:                       # board unplugged
                print(f"[station] serial port lost: {e}")
                stop.set()
                break
            if not data:
                continue
            buf += data
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                line = raw.decode("utf-8", "replace").strip()
                if line:
                    handle(now_text(), line)

    def read_replay():
        prev = None
        with open(a.replay, encoding="utf-8") as f:
            for row in f:
                row = row.rstrip("\n")
                if not row or stop.is_set():
                    continue
                pc_time, _, line = row.partition(",")
                try:
                    t = dt.datetime.fromisoformat(pc_time).timestamp()
                except ValueError:
                    continue
                if prev is not None and a.speed > 0:
                    time.sleep(min(max(t - prev, 0) / a.speed, 2.0))
                prev = t
                handle(pc_time, line)
        print("[station] replay finished" + (" (Ctrl+C to quit; the page stays up)" if web else ""))

    if a.replay and not web:                             # no page to keep open: convert the file and finish
        read_replay()
        session.close()
        return
    threading.Thread(target=read_replay if a.replay else read_serial, daemon=True).start()
    if ser:
        time.sleep(0.6)
        send_command("info")                             # the answer tells us the node number
        print('[station] type a command for the board ("help"), "!text" for a note, Ctrl+C to quit')

    try:
        while not stop.is_set():
            try:
                send_command(input())
            except EOFError:                             # no keyboard (started from a script): just keep logging
                while not stop.is_set():
                    time.sleep(0.5)
    except KeyboardInterrupt:
        pass
    stop.set()
    time.sleep(0.2)
    session.close()
    if ser:
        ser.close()
    print("\n[station] stopped")


if __name__ == "__main__":
    main()
