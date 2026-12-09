#ifndef HEAT_CAN_DECODER
#define HEAT_CAN_DECODER

#include <stdint.h>
#include <stddef.h>

// Decodes the Logamatic 4000 monitor/config frames on the ESP and publishes
// every value as its own MQTT topic: <prefix>data/<Monitor>/<Value>
// (retained, only on change). Optionally announces each value to Home Assistant
// via MQTT discovery. Port of the decoding logic of
// https://github.com/baetzst/Buderus-Logamatic-for-iobroker (MIT), which in turn
// is based on https://github.com/flyingflo/logamatic by Florian Achleitner.

struct DecoderConfig {
  bool decode;               // publish decoded values (decoding itself always runs)
  bool ha;                   // publish Home Assistant discovery
  const char* prefix;        // topic prefix incl. trailing '/'
  const char* haPrefix;      // discovery prefix, usually "homeassistant"
  const char* hostname;
  const char* version;
  uint32_t chipId;
  const char* availTopic;    // status/connection ("Online, HELLO" / "Offline")
  const char* burnerTopic;   // status/burnerOn  "1"/"0"
  const char* lockStateTopic;  // status/lockout "1"/"0"
  const char* lockCmdTopic;    // cmd/lockout    "1"/"0"
  bool (*publish)(const char* topic, const char* payload, bool retain);
};

void decoderInit(const DecoderConfig& c);
// Calls cb for every value decoded so far (used by the web interface).
typedef void (*DecoderValueCb)(void* ctx, const char* monitor, const char* name, const char* value);
void decoderEach(DecoderValueCb cb, void* ctx);
// Feed every received CAN frame (RTR frames and frames != 8 bytes are ignored).
void decoderFeed(uint32_t id, bool rtr, const uint8_t* data, uint8_t len);
// After (re)connecting to the broker or when Home Assistant restarts:
// re-announce everything (device entities now, sensors with their next value).
void decoderRepublish();
// "<haPrefix>/status": Home Assistant sends "online" there when it (re)starts.
const char* decoderHaStatusTopic();
void decoderMqtt(const char* topic, const uint8_t* payload, unsigned int len);

#endif
