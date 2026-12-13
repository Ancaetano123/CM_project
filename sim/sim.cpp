// PC simulation of the test bench: runs the real test logic (firmware/src/bench.h) for several
// simulated boards that share a simulated radio channel. Linux or WSL only.
//
// What is real here: the logic, the packet formats, the timetable, the log lines.
// What is NOT real: the radio channel. Path loss, noise, fading and collisions follow a simple
// model with made-up numbers. Use the output to test tools and analysis code, never as results.
//
// Each board runs as its own process (so it has its own copy of the firmware state). The parent
// process is the scheduler: it owns the clock and lets exactly one board run at a time, which
// makes every run repeatable.
#include <fcntl.h>
#include <math.h>
#include <semaphore.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../firmware/src/bench.h"

// ---- shared between the scheduler and the board processes ---------------------------------------------
static const int MAX_NODES = 6, MAX_TX = 64, MAX_LINES = 64, MAX_WAY = 16, RXQ = 8;

struct SimTx {
  bool     used;
  int      src;
  uint64_t t0, t1;              // global time
  PhyCfg   phy;
  uint8_t  sync;                // LoRa sync word of this packet (0x12 for our boards)
  bool     iq;                  // true = mirrored chirps
  bool     hdrOk;               // false = a header our radio cannot read (made-up "other vendor" format)
  uint8_t  len;
  uint8_t  data[255];
  bool     delivered;
};

struct QueuedRx { RxPacket p; uint64_t at; };   // "at" in global time

struct Node {
  sem_t    wake;
  // set from the command line
  uint8_t  id;
  bool     nesso;
  double   skewPpm;             // clock error of this board
  double   bootUs;              // what its clock shows at global time 0
  double   xtalPpm;             // radio frequency error
  double   rssiOffsetDb;        // how far its RSSI reading is off
  int      nWay; double wayT[MAX_WAY], wayX[MAX_WAY];   // position over time (metres on a line)
  int      nLines; double lineAt[MAX_LINES]; char lines[MAX_LINES][160]; int nextLine;
  // a simulated USB pen (--pen): not a board of ours, it only sends a text message every few seconds
  bool     pen;
  uint8_t  penSync; bool penIq, penHdrOk; int penLen; double penPeriodS, penStartS, penDriftPpmMin;
  // run-time state
  bool     lna, rxOn;
  bool     raw, rawIq;          // raw listening (the "listen" command)
  uint8_t  rawSync, sense;
  PhyCfg   phy;
  uint64_t rxSince;
  bool     waiting, wantPacket, wantLine;
  uint64_t wakeAt;
  int      rxHead, rxCount;
  QueuedRx rxq[RXQ];
};

struct Shared {
  sem_t    sched;
  uint64_t now;                 // global time in microseconds
  int      nNodes;
  Node     node[MAX_NODES];
  SimTx    tx[MAX_TX];
  double   extraLoss[MAX_NODES][MAX_NODES];
  // channel model
  double   pathExp, fadeSigma, noiseFigure;
  uint64_t rng;
  bool     trace;
};

static Shared* S = nullptr;
static int     g_me = -1;        // index of this process's board, -1 in the scheduler
static FILE*   g_log = nullptr;
static time_t  g_epoch = 0;
static char    g_outDir[256] = "sim_out";

// ---- helpers -------------------------------------------------------------------------------------------
static double rnd01() {                      // xorshift, only used by the scheduler: runs repeat exactly
  S->rng ^= S->rng << 13; S->rng ^= S->rng >> 7; S->rng ^= S->rng << 17;
  return (double)(S->rng >> 11) / 9007199254740992.0;
}
static double rndNormal() {
  double u1 = rnd01(), u2 = rnd01();
  if (u1 < 1e-12) u1 = 1e-12;
  return sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2);
}
static uint64_t toLocal(const Node& n, uint64_t g) { return (uint64_t)(n.bootUs + (double)g * (1.0 + n.skewPpm * 1e-6)); }
static uint64_t toGlobal(const Node& n, uint64_t l) {
  const double g = ((double)l - n.bootUs) / (1.0 + n.skewPpm * 1e-6);
  return g <= 0 ? 0 : (uint64_t)(g + 0.5);
}
static double positionAt(const Node& n, uint64_t g) {
  const double t = g / 1e6;
  if (n.nWay == 0) return 0;
  if (t <= n.wayT[0]) return n.wayX[0];
  for (int i = 1; i < n.nWay; i++) {
    if (t <= n.wayT[i]) {
      const double f = (t - n.wayT[i - 1]) / (n.wayT[i] - n.wayT[i - 1]);
      return n.wayX[i - 1] + f * (n.wayX[i] - n.wayX[i - 1]);
    }
  }
  return n.wayX[n.nWay - 1];
}

// ---- hal.h for a simulated board --------------------------------------------------------------------------
static void blockUntil(uint64_t globalT, bool wantPacket, bool wantLine) {
  Node& n = S->node[g_me];
  n.wakeAt = globalT;  n.wantPacket = wantPacket;  n.wantLine = wantLine;  n.waiting = true;
  sem_post(&S->sched);
  sem_wait(&n.wake);
  n.waiting = false;
}

uint64_t halNowUs() { return toLocal(S->node[g_me], S->now); }

void halLog(const char* fmt, ...) {
  char buf[400];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  // same shape as the raw log of tools/station.py: PC time, then the line the board printed
  const time_t sec = g_epoch + (time_t)(S->now / 1000000ULL);
  struct tm tmv;
  gmtime_r(&sec, &tmv);
  char ts[40];
  strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%S", &tmv);
  fprintf(g_log, "%s.%03u,%s\n", ts, (unsigned)((S->now % 1000000ULL) / 1000), buf);
  fflush(g_log);
}

bool halRadioApply(const PhyCfg& c) {
  Node& n = S->node[g_me];
  n.rxOn = false;
  n.phy = c;
  blockUntil(S->now + 3000, false, false);   // a few milliseconds of SPI traffic
  return true;
}

// Puts one packet on the simulated air and returns when it is out. g0/g1: global start and end time.
static void simTransmit(const PhyCfg& phy, uint8_t sync, bool iq, bool hdrOk, const uint8_t* data, size_t len, uint64_t* g0, uint64_t* g1) {
  *g0 = S->now + 2000;
  *g1 = *g0 + loraToaUs(phy.sf, phy.bwHz, phy.cr, len);
  int slot = -1;
  for (int i = 0; i < MAX_TX; i++) if (!S->tx[i].used) { slot = i; break; }
  if (slot < 0) { fprintf(stderr, "sim: transmission table full\n"); exit(2); }
  SimTx& t = S->tx[slot];
  t.used = true;  t.src = g_me;  t.t0 = *g0;  t.t1 = *g1;  t.phy = phy;  t.len = (uint8_t)len;  t.delivered = false;
  t.sync = sync;  t.iq = iq;  t.hdrOk = hdrOk;
  memcpy(t.data, data, len);
  blockUntil(*g1 + 100, false, false);
}

TxResult halRadioSend(const uint8_t* data, size_t len) {
  Node& n = S->node[g_me];
  n.rxOn = false;
  uint64_t g0, g1;
  simTransmit(n.phy, LORA_SYNC, false, true, data, len, &g0, &g1);
  TxResult r = {true, toLocal(n, g0), toLocal(n, g1)};
  return r;
}

bool halRadioListen() {
  Node& n = S->node[g_me];
  n.rxOn = true;
  n.rxSince = S->now;
  n.rxCount = 0;                               // anything received before is gone
  return true;
}

HalEvent halWait(uint64_t untilUs, RxPacket* p, char* line, size_t lineCap) {
  Node& n = S->node[g_me];
  const uint64_t gUntil = toGlobal(n, untilUs);
  for (;;) {
    if (n.rxOn && n.rxCount > 0 && n.rxq[n.rxHead].at <= S->now) {
      *p = n.rxq[n.rxHead].p;
      p->tUs = toLocal(n, n.rxq[n.rxHead].at);
      n.rxHead = (n.rxHead + 1) % RXQ;
      n.rxCount--;
      return EV_PACKET;
    }
    if (n.nextLine < n.nLines && n.lineAt[n.nextLine] * 1e6 <= (double)S->now) {
      strncpy(line, n.lines[n.nextLine++], lineCap - 1);
      line[lineCap - 1] = 0;
      return EV_LINE;
    }
    if (halNowUs() >= untilUs) return EV_TIMEOUT;        // judged on the board's own clock, as on the real board
    blockUntil(gUntil > S->now ? gUntil : S->now + 1, n.rxOn, true);
  }
}

bool halRawBegin(const RawCfg& c) {
  Node& n = S->node[g_me];
  n.rxOn = false;
  n.phy.freqHz = c.freqHz;  n.phy.bwHz = c.bwHz;  n.phy.sf = c.sf;  n.phy.cr = 5;
  n.raw = true;  n.rawSync = c.sync;  n.rawIq = c.invertIq;  n.sense = 0;
  blockUntil(S->now + 4000, false, false);   // a few milliseconds of SPI traffic
  return halRadioListen();
}
uint8_t halRawSense() { Node& n = S->node[g_me]; const uint8_t s = n.sense; n.sense = 0; return s; }
void halRawEnd() {
  Node& n = S->node[g_me];
  n.raw = false;  n.rxOn = false;  n.sense = 0;
  blockUntil(S->now + 3000, false, false);
}

static uint8_t g_simId = 0;
uint8_t  halNodeId() { return g_simId ? g_simId : S->node[g_me].id; }
void     halSetNodeId(uint8_t id) { g_simId = id; }
int8_t   halPwrMin() { return S->node[g_me].nesso ? -9 : 4; }
int8_t   halPwrMax() { return MAX_PWR_DBM; }
bool     halSetLna(bool on) { if (S->node[g_me].nesso) return false; S->node[g_me].lna = on; return true; }
uint32_t halRandom() { return 0x1200u + (uint32_t)g_me * 0x1100u; }
void     halInfo(char* out, size_t cap) { snprintf(out, cap, "board=%s,radiolib=sim,radio=ok,code=0,SIMULATED=1", S->node[g_me].nesso ? "nesso_n1" : "heltec_v4"); }
void     halUi(const char*, const char*, const char*, const char*) {}
void     halSetBeep(bool) {}
void     halBeep(float) {}

// ---- a made-up USB pen ----------------------------------------------------------------------------------------
// It stands for "a LoRa device that is not ours": other sync word, perhaps mirrored chirps, a few
// bytes of its own in front of the text. It never listens. Used to test the "listen" command.
static void penMain() {
  Node& n = S->node[g_me];
  uint64_t next = (uint64_t)(n.penStartS * 1e6);
  for (unsigned seq = 0;; seq++) {
    if (next > S->now) blockUntil(next, false, false);
    uint8_t msg[255];
    msg[0] = 0xA5;  msg[1] = 0x00;  msg[2] = (uint8_t)n.id;  msg[3] = 0x7E;      // invented vendor bytes
    char body[64];
    snprintf(body, sizeof(body), "W,SIM0,%03u,999,", seq % 1000);
    uint8_t cs = 0;
    for (const char* c = body; *c; c++) cs ^= (uint8_t)*c;
    int len = 4 + snprintf((char*)msg + 4, sizeof(msg) - 4, "$%s*%02X\n", body, cs);
    while (len < n.penLen) msg[len++] = 'x';
    uint64_t g0, g1;
    simTransmit(n.phy, n.penSync, n.penIq, n.penHdrOk, msg, (size_t)len, &g0, &g1);
    halLog("PENSIM,tx,seq=%u,len=%d,t_start_s=%.3f,toa_ms=%.1f", seq, len, g0 / 1e6, (g1 - g0) / 1e3);
    next += (uint64_t)(n.penPeriodS * 1e6);
  }
}

// ---- the channel model (scheduler side) -----------------------------------------------------------------------
static double rxPowerDbm(const SimTx& t, int rx) {
  const Node& a = S->node[t.src];
  const Node& b = S->node[rx];
  double d = fabs(positionAt(a, t.t0) - positionAt(b, t.t0));
  if (d < 1.0) d = 1.0;
  const double pl = 31.2 + 10.0 * S->pathExp * log10(d) + S->extraLoss[t.src][rx];   // 31.2 dB = free space at 1 m, 868 MHz
  return t.phy.pwrDbm - pl;
}

static void deliver(const SimTx& t) {
  for (int r = 0; r < S->nNodes; r++) {
    if (r == t.src) continue;
    Node& n = S->node[r];
    const uint32_t sym = loraSymbolUs(t.phy.sf, t.phy.bwHz);
    const bool tuned = n.rxOn && n.phy.freqHz == t.phy.freqHz && n.phy.bwHz == t.phy.bwHz && n.phy.sf == t.phy.sf
                    && (n.raw ? n.rawIq : false) == t.iq;           // mirrored chirps are invisible to a normal receiver
    if (!tuned || n.rxSince > t.t0 + 4ULL * sym) continue;          // not listening when the preamble came

    const double fade = S->fadeSigma * rndNormal();
    const double prx = rxPowerDbm(t, r) + fade;
    const double nf = S->noiseFigure - (n.lna ? 4.0 : 0.0);
    const double noise = -174.0 + 10.0 * log10((double)t.phy.bwHz) + nf;
    const double snr = prx - noise;

    // Another sync word: the radio sees the preamble and then drops the packet. Only "listen" reports that.
    if ((n.raw ? n.rawSync : LORA_SYNC) != t.sync) {
      if (n.raw && snr > loraSnrLimitX10(t.phy.sf) / 10.0) n.sense |= SENSE_PREAMBLE;
      continue;
    }
    if (!t.hdrOk) {                                                 // right sync word, unreadable header
      if (n.raw && snr > loraSnrLimitX10(t.phy.sf) / 10.0) n.sense |= SENSE_PREAMBLE | SENSE_HEADER_ERR;
      continue;
    }

    // other transmissions on the air at the same time, on the same channel
    bool lost = false, damaged = false, busy = false;
    for (int i = 0; i < MAX_TX; i++) {
      const SimTx& o = S->tx[i];
      if (!o.used || &o == &t || o.src == r) continue;
      if (o.t1 <= t.t0 || o.t0 >= t.t1 || o.phy.freqHz != t.phy.freqHz) continue;
      const bool same = (o.phy.sf == t.phy.sf && o.phy.bwHz == t.phy.bwHz);
      if (same) {
        // One receiver follows one packet: the one whose preamble came first. If both began within two
        // symbols of each other it follows the stronger one (compared without fading, so that exactly
        // one of the two is handed to the receiver).
        const double pT = rxPowerDbm(t, r), pO = rxPowerDbm(o, r);
        const int64_t lead = (int64_t)t.t0 - (int64_t)o.t0;          // > 0: the other one began first
        const bool heardOther = pO - noise > loraSnrLimitX10(o.phy.sf) / 10.0 - 4.0;
        const bool otherWins = lead > 2 * (int64_t)sym || (lead >= -2 * (int64_t)sym && (pO > pT || (pO == pT && &o < &t)));
        if (heardOther && otherWins) { busy = true; break; }
      }
      const double sir = prx - (rxPowerDbm(o, r) + S->fadeSigma * rndNormal());
      const double need = same ? 6.0 : -(2.0 * t.phy.sf - 4.0);
      if (sir < need) { lost = true; damaged = (sir > need - 8.0); }
    }
    if (busy) continue;                                             // the receiver was following the other packet

    // success probability: a steep curve around the demodulation limit of the spreading factor
    const double mid = loraSnrLimitX10(t.phy.sf) / 10.0 - 0.3 * (t.phy.cr - 5) + 0.5 * log2((double)t.len / 20.0);
    const double pOk = 1.0 / (1.0 + exp(-(snr - mid) / 0.6));
    const double u = rnd01();
    bool crcOk = !lost && u < pOk;
    if (!crcOk && !damaged && rnd01() > 0.4) continue;              // often nothing at all is received
    if (!crcOk && snr < mid - 4.0) continue;                        // far too weak: no header either

    QueuedRx q;
    memcpy(q.p.data, t.data, t.len);
    q.p.len = t.len;
    q.p.crcOk = crcOk;
    if (!crcOk) {                                                   // flip some bits
      const int flips = 1 + (int)(rnd01() * t.len * 0.4);
      for (int k = 0; k < flips; k++) q.p.data[(int)(rnd01() * t.len)] ^= (uint8_t)(1 << (int)(rnd01() * 8));
    }
    // what the SX1262 would report: SNR in quarter dB that stops rising around +12 dB,
    // RSSI that cannot fall below the noise floor
    double snrRep = snr + 0.6 * rndNormal();
    if (snrRep > 12.5) snrRep = 12.5 - fabs(0.3 * rndNormal());
    if (snrRep < -22) snrRep = -22;
    q.p.snr = (float)(round(snrRep * 4.0) / 4.0);
    const double both = 10.0 * log10(pow(10.0, prx / 10.0) + pow(10.0, noise / 10.0));
    q.p.rssi = (float)(round((both + n.rssiOffsetDb + (n.lna ? 22.0 : 0.0) + 0.8 * rndNormal()) * 2.0) / 2.0);
    const double srcPpm = S->node[t.src].xtalPpm + S->node[t.src].penDriftPpmMin * (t.t0 / 60e6);   // only pens drift
    q.p.ferrHz = (int32_t)((srcPpm - n.xtalPpm) * 868.0 + 25.0 * rndNormal());
    q.at = t.t1 + 300;
    if (n.rxCount < RXQ) { n.rxq[(n.rxHead + n.rxCount) % RXQ] = q; n.rxCount++; }
    if (n.raw) n.sense |= SENSE_PREAMBLE | SENSE_HEADER_OK;
    if (S->trace) fprintf(stderr, "[%.3f] node%d -> node%d sf%u len%u snr %.1f %s\n", t.t1 / 1e6, S->node[t.src].id, n.id, t.phy.sf, t.len, snr, crcOk ? "ok" : "crc");
  }
}

// ---- command line ------------------------------------------------------------------------------------------------
static void usage() {
  fprintf(stderr,
    "sim --node id,type,x[,skew_ppm]  (type heltec|nesso, x in metres; give it once per board)\n"
    "    --move id,t_s,x_m             waypoint: board id is at x at time t (straight lines in between)\n"
    "    --loss idA,idB,dB             extra loss between two boards (walls)\n"
    "    --cmd id,t_s,\"text\"           type a command on board id at time t\n"
    "    --pen id,x,freq_mhz,sf,bw_khz,sync_hex,iq,period_s,len[,hdr_ok[,ppm[,ppm_per_min[,start_s]]]]\n"
    "                                  a made-up USB pen: sends a text message every period_s (10 dBm)\n"
    "    --exp 2.7 --sigma 2 --nf 6    path loss exponent, fading in dB, receiver noise figure\n"
    "    --until seconds --seed n --out folder --date 2000-01-01T00:00:00 --trace\n");
  exit(1);
}
static int nodeIndex(int id) {
  for (int i = 0; i < S->nNodes; i++) if (S->node[i].id == id) return i;
  fprintf(stderr, "sim: no board with id %d\n", id);
  exit(1);
}

int main(int argc, char** argv) {
  S = (Shared*)mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (S == MAP_FAILED) { perror("mmap"); return 1; }
  memset(S, 0, sizeof(Shared));
  S->pathExp = 2.7;  S->fadeSigma = 2.0;  S->noiseFigure = 6.0;  S->rng = 88172645463325252ULL;
  double until = 600;
  struct tm tmv;
  memset(&tmv, 0, sizeof(tmv));
  strptime("2000-01-01T00:00:00", "%Y-%m-%dT%H:%M:%S", &tmv);
  g_epoch = timegm(&tmv);

  for (int i = 1; i < argc; i++) {
    const char* a = argv[i];
    const char* v = (i + 1 < argc) ? argv[i + 1] : "";
    if (!strcmp(a, "--node")) {
      Node& n = S->node[S->nNodes];
      char type[16] = "";
      int id = 0;
      double x = 0, skew = 0;
      const int got = sscanf(v, "%d,%15[^,],%lf,%lf", &id, type, &x, &skew);
      if (got < 3 || S->nNodes >= MAX_NODES) usage();
      n.id = (uint8_t)id;  n.nesso = !strcmp(type, "nesso");
      n.skewPpm = got >= 4 ? skew : (S->nNodes * 7.0 - 5.0);
      n.bootUs = 2.0e6 + S->nNodes * 1.37e6;
      n.xtalPpm = S->nNodes * 1.3 - 0.9;
      n.rssiOffsetDb = n.nesso ? 6.0 : 0.0;
      n.nWay = 1;  n.wayT[0] = 0;  n.wayX[0] = x;
      S->nNodes++;  i++;
    } else if (!strcmp(a, "--pen")) {
      Node& n = S->node[S->nNodes];
      int id = 0, sf = 7, bw = 125, iq = 0, len = 24, hdr = 1;
      unsigned sync = 0x12;
      double x = 0, f = 866.0, period = 10, ppm = 8.0, drift = 0, start = 1.0;
      const int got = sscanf(v, "%d,%lf,%lf,%d,%d,%x,%d,%lf,%d,%d,%lf,%lf,%lf", &id, &x, &f, &sf, &bw, &sync, &iq, &period, &len, &hdr, &ppm, &drift, &start);
      if (got < 9 || S->nNodes >= MAX_NODES || len < 24 || len > 255 || period <= 0) usage();
      n.id = (uint8_t)id;  n.pen = true;
      n.phy.freqHz = (uint32_t)(f * 1e6 + 0.5);  n.phy.sf = (uint8_t)sf;  n.phy.bwHz = (uint32_t)bw * 1000;  n.phy.cr = 5;  n.phy.pwrDbm = 10;
      n.penSync = (uint8_t)sync;  n.penIq = iq != 0;  n.penHdrOk = hdr != 0;  n.penLen = len;  n.penPeriodS = period;
      n.penStartS = start;  n.penDriftPpmMin = drift;
      n.skewPpm = 0;  n.bootUs = 0;  n.xtalPpm = ppm;  n.rssiOffsetDb = 0;
      n.nWay = 1;  n.wayT[0] = 0;  n.wayX[0] = x;
      S->nNodes++;  i++;
    } else if (!strcmp(a, "--move")) {
      int id; double t, x;
      if (sscanf(v, "%d,%lf,%lf", &id, &t, &x) != 3) usage();
      Node& n = S->node[nodeIndex(id)];
      if (n.nWay < MAX_WAY) { n.wayT[n.nWay] = t; n.wayX[n.nWay] = x; n.nWay++; }
      i++;
    } else if (!strcmp(a, "--loss")) {
      int ia, ib; double db;
      if (sscanf(v, "%d,%d,%lf", &ia, &ib, &db) != 3) usage();
      S->extraLoss[nodeIndex(ia)][nodeIndex(ib)] = db;
      S->extraLoss[nodeIndex(ib)][nodeIndex(ia)] = db;
      i++;
    } else if (!strcmp(a, "--cmd")) {
      int id; double t; int used = 0;
      if (sscanf(v, "%d,%lf,%n", &id, &t, &used) < 2 || used == 0) usage();
      Node& n = S->node[nodeIndex(id)];
      if (n.nLines < MAX_LINES) { n.lineAt[n.nLines] = t; strncpy(n.lines[n.nLines], v + used, 159); n.nLines++; }
      i++;
    } else if (!strcmp(a, "--exp"))   { S->pathExp = atof(v); i++; }
    else if (!strcmp(a, "--sigma"))   { S->fadeSigma = atof(v); i++; }
    else if (!strcmp(a, "--nf"))      { S->noiseFigure = atof(v); i++; }
    else if (!strcmp(a, "--until"))   { until = atof(v); i++; }
    else if (!strcmp(a, "--seed"))    { S->rng ^= (uint64_t)atoll(v) * 0x9E3779B97F4A7C15ULL; i++; }
    else if (!strcmp(a, "--out"))     { strncpy(g_outDir, v, sizeof(g_outDir) - 1); i++; }
    else if (!strcmp(a, "--date"))    { strptime(v, "%Y-%m-%dT%H:%M:%S", &tmv); g_epoch = timegm(&tmv); i++; }
    else if (!strcmp(a, "--trace"))   { S->trace = true; }
    else usage();
  }
  if (S->nNodes < 1) usage();
  char cmd[300];
  snprintf(cmd, sizeof(cmd), "mkdir -p '%s'", g_outDir);
  if (system(cmd) != 0) return 1;

  sem_init(&S->sched, 1, 0);
  pid_t pids[MAX_NODES];
  for (int i = 0; i < S->nNodes; i++) {
    Node& n = S->node[i];
    sem_init(&n.wake, 1, 0);
    n.waiting = true;  n.wakeAt = 100000ULL * (i + 1);              // boards boot one after another
    pids[i] = fork();
    if (pids[i] == 0) {                                             // ---- a board process ----
      g_me = i;
      char path[320];
      snprintf(path, sizeof(path), "%s/%s%u.log", g_outDir, n.pen ? "pen" : "node", n.id);
      g_log = fopen(path, "w");
      if (!g_log) { perror(path); _exit(1); }
      sem_wait(&n.wake);
      n.waiting = false;
      if (n.pen) penMain();
      benchSetup();
      for (;;) benchLoop();
    }
  }

  // ---- the scheduler ----
  const uint64_t tEnd = (uint64_t)(until * 1e6);
  for (;;) {
    uint64_t next = UINT64_MAX;
    for (int i = 0; i < MAX_TX; i++) if (S->tx[i].used && !S->tx[i].delivered && S->tx[i].t1 < next) next = S->tx[i].t1;
    for (int i = 0; i < S->nNodes; i++) {
      const Node& n = S->node[i];
      if (!n.waiting) continue;
      uint64_t t = n.wakeAt;
      if (n.wantPacket && n.rxCount > 0 && n.rxq[n.rxHead].at < t) t = n.rxq[n.rxHead].at;
      if (n.wantLine && n.nextLine < n.nLines && (uint64_t)(n.lineAt[n.nextLine] * 1e6) < t) t = (uint64_t)(n.lineAt[n.nextLine] * 1e6);
      if (t < next) next = t;
    }
    if (next == UINT64_MAX || next > tEnd) break;
    if (next > S->now) S->now = next;

    bool did = false;
    for (int i = 0; i < MAX_TX; i++) {
      SimTx& t = S->tx[i];
      if (t.used && !t.delivered && t.t1 <= S->now) { deliver(t); t.delivered = true; did = true; }
      if (t.used && t.delivered && t.t1 + 5000000ULL < S->now) t.used = false;     // forget old transmissions
    }
    for (int i = 0; i < S->nNodes && !did; i++) {
      Node& n = S->node[i];
      if (!n.waiting) continue;
      const bool due = n.wakeAt <= S->now
                    || (n.wantPacket && n.rxCount > 0 && n.rxq[n.rxHead].at <= S->now)
                    || (n.wantLine && n.nextLine < n.nLines && n.lineAt[n.nextLine] * 1e6 <= (double)S->now);
      if (!due) continue;
      sem_post(&n.wake);
      sem_wait(&S->sched);                                           // until that board waits again
      did = true;
    }
  }
  for (int i = 0; i < S->nNodes; i++) { kill(pids[i], SIGKILL); waitpid(pids[i], nullptr, 0); }
  fprintf(stderr, "sim: stopped at %.1f s, logs in %s/\n", S->now / 1e6, g_outDir);
  return 0;
}
