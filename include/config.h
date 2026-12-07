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
  char webPass[33];       // password for the web interface (user: admin)
  uint8_t canBitrateIdx;  // index into CAN_BITRATE_NAMES / bitrates[]
};

extern Config cfg;

// Fallback AP used when no WiFi is configured or the connection fails.
#define SETUP_AP_PASSWORD "heatcan-setup"

extern const char* const CAN_BITRATE_NAMES[];
extern const size_t CAN_BITRATE_COUNT;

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
