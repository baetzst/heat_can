#include "canlog.h"

static CanLogEntry ring[CANLOG_SIZE];
static uint32_t nextSeq = 0;
static uint32_t rxCount = 0;
static uint32_t txCount = 0;

void canLogAdd(bool tx, uint32_t id, bool rtr, const uint8_t* data, uint8_t len) {
  CanLogEntry& e = ring[nextSeq % CANLOG_SIZE];
  e.ms = millis();
  e.id = id;
  e.tx = tx;
  e.rtr = rtr;
  e.len = len > 8 ? 8 : len;
  memset(e.data, 0, sizeof(e.data));
  if (data) memcpy(e.data, data, e.len);
  if (tx) txCount++; else rxCount++;
  nextSeq++;
}

void canLogCounts(uint32_t& rx, uint32_t& tx) {
  rx = rxCount;
  tx = txCount;
}

uint32_t canLogNext() {
  return nextSeq;
}

uint32_t canLogOldest() {
  return nextSeq > CANLOG_SIZE ? nextSeq - CANLOG_SIZE : 0;
}

bool canLogGet(uint32_t seq, CanLogEntry& e) {
  if (seq >= nextSeq || seq < canLogOldest()) return false;
  e = ring[seq % CANLOG_SIZE];
  return true;
}
