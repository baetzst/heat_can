#pragma once
#include <Arduino.h>

// In-RAM ring buffer of the last CAN frames (RX and TX), shown on the web
// interface's log page. Not persisted, lost on reboot.

#define CANLOG_SIZE 128

struct CanLogEntry {
  uint32_t ms;     // millis() at capture time
  uint32_t id;
  uint8_t tx;      // 0 = received from bus, 1 = sent to bus
  uint8_t rtr;
  uint8_t len;
  uint8_t data[8];
};

void canLogAdd(bool tx, uint32_t id, bool rtr, const uint8_t* data, uint8_t len);
uint32_t canLogNext();                                   // sequence number of the next entry
bool canLogGet(uint32_t seq, CanLogEntry& e);            // false if overwritten or not yet written
void canLogCounts(uint32_t& rx, uint32_t& tx);           // frames seen since boot
uint32_t canLogOldest();                                 // oldest sequence number still available
