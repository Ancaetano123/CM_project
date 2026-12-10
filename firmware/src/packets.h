// Packet formats. Every packet starts with the same 12 bytes; longer packets continue with a
// known filler pattern, so the receiver can count wrong bits in packets that fail the checksum.
#pragma once
#include <stddef.h>
#include <stdint.h>

static const uint8_t PKT_MAGIC   = 0xC5;   // marks packets of this firmware
static const uint8_t PKT_MIN_LEN = 12;

enum PktType : uint8_t {
  PKT_DATA     = 1,   // test packet of a sweep
  PKT_PING     = 2,   // asks for an answer
  PKT_PONG     = 3,   // the answer; carries how well the ping was heard
  PKT_START    = 4,   // describes the test that is about to begin (see plan.h)
  PKT_ACK      = 5,   // "I heard the START"
  PKT_ADR_DATA = 6,   // uplink of the self-adapting link
  PKT_ADR_ACK  = 7,   // its answer; carries the spreading factor to use next
  PKT_SHADOW   = 8,   // deliberate interference for the collision experiment
  PKT_STOP     = 9,   // "the test was stopped by hand": lets the receiving board leave early
};

// Common header:
//   [0] magic  [1] type  [2] sender  [3..4] run  [5..6] cfg  [7..8] seq  [9] a  [10] b  [11] c
// a, b, c depend on the type:
//   DATA, PING, SHADOW: a = transmit power (dBm)
//   PONG, ACK:          a = transmit power, b = RSSI of the packet being answered (dBm),
//                       c = its SNR in quarter dB
//   ADR_DATA:           a = transmit power, b = spreading factor in use
//   ADR_ACK:            a = spreading factor to use next, b = RSSI, c = SNR in quarter dB
struct PktHeader {
  uint8_t  type;
  uint8_t  src;
  uint16_t run;
  uint16_t cfg;
  uint16_t seq;
  int8_t   a, b, c;
};

static const uint16_t CFG_HELLO = 0xFFFF;   // cfg value of the "hello" ping on the rendezvous settings

inline uint8_t pktFiller(size_t i) { return (uint8_t)(i * 37 + 11); }

inline size_t pktBuild(uint8_t* out, uint8_t len, const PktHeader& h) {
  if (len < PKT_MIN_LEN) len = PKT_MIN_LEN;
  out[0] = PKT_MAGIC;
  out[1] = h.type;
  out[2] = h.src;
  out[3] = (uint8_t)(h.run & 0xFF);  out[4] = (uint8_t)(h.run >> 8);
  out[5] = (uint8_t)(h.cfg & 0xFF);  out[6] = (uint8_t)(h.cfg >> 8);
  out[7] = (uint8_t)(h.seq & 0xFF);  out[8] = (uint8_t)(h.seq >> 8);
  out[9] = (uint8_t)h.a;  out[10] = (uint8_t)h.b;  out[11] = (uint8_t)h.c;
  for (size_t i = PKT_MIN_LEN; i < len; i++) out[i] = pktFiller(i);
  return len;
}

inline bool pktParse(const uint8_t* d, size_t len, PktHeader* h) {
  if (len < PKT_MIN_LEN || d[0] != PKT_MAGIC) return false;
  h->type = d[1];
  h->src  = d[2];
  h->run  = (uint16_t)(d[3] | (d[4] << 8));
  h->cfg  = (uint16_t)(d[5] | (d[6] << 8));
  h->seq  = (uint16_t)(d[7] | (d[8] << 8));
  h->a = (int8_t)d[9];  h->b = (int8_t)d[10];  h->c = (int8_t)d[11];
  return true;
}

// Number of wrong bits in the filler part of a received packet.
inline uint16_t pktFillerBitErrors(const uint8_t* d, size_t len) {
  uint16_t wrong = 0;
  for (size_t i = PKT_MIN_LEN; i < len; i++) {
    uint8_t x = (uint8_t)(d[i] ^ pktFiller(i));
    while (x) { wrong += (x & 1); x >>= 1; }
  }
  return wrong;
}

inline const char* pktTypeName(uint8_t t) {
  switch (t) {
    case PKT_DATA:     return "data";
    case PKT_PING:     return "ping";
    case PKT_PONG:     return "pong";
    case PKT_START:    return "start";
    case PKT_ACK:      return "ack";
    case PKT_ADR_DATA: return "adr_data";
    case PKT_ADR_ACK:  return "adr_ack";
    case PKT_SHADOW:   return "shadow";
    case PKT_STOP:     return "stop";
    default:           return "other";
  }
}

inline int8_t pktClampI8(float v) {
  if (v > 127) return 127;
  if (v < -128) return -128;
  return (int8_t)(v < 0 ? v - 0.5f : v + 0.5f);
}
