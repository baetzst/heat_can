#ifndef HEAT_CAN_CONFIG
#define HEAT_CAN_CONFIG

#include <Arduino.h>

// Runtime configuration, persisted as key=value text in LittleFS (/config.txt).
// Everything that used to be a hardcoded constant lives here and is editable
// through the web interface (see webconfig.cpp).
struct Config {
  char wifiSsid[33];
  char wifiPass[65];
  char hostname[33];
  char mqttServer[65];
  uint16_t mqttPort;
  char mqttUser[33];
  char mqttPass[65];
  char topicPrefix[64];   // always ends with '/'
  char otaPass[33];
  char webPass[33];       // password for the web interface (no user name)
  bool raw;               // publish raw CAN frames (<prefix>can/raw/recv)
  bool decode;            // publish decoded values as <prefix>data/... (decoding itself always runs)
  bool haDisc;            // Home Assistant MQTT discovery
  char haPrefix[33];      // discovery prefix (default "homeassistant")
  bool gpioIn[2];         // optional GPIO inputs  in1 (D2), in2 (D3)
  bool gpioOut[2];        // optional GPIO outputs out1 (D4), out2 (D0)
};

extern Config cfg;

// Fallback AP used when no WiFi is configured or the connection fails.

void configDefaults();
bool configLoad();             // loads from flash; falls back to defaults. false if nothing stored
bool configSave();             // false on flash error
void configReset();            // deletes the stored config
bool configHasWifi();
void configCopyStr(char* dst, size_t cap, const String& v);  // bounded copy, strips CR/LF
void configNormalizePrefix(char* prefix, size_t cap);        // ensures trailing '/'

// Writes "<topicPrefix><suffix>" into dst.
void buildTopic(char* dst, size_t cap, const char* suffix);

#endif /* HEAT_CAN_CONFIG */
