#include <LittleFS.h>
#include "config.h"

Config cfg;

static const char* CONFIG_FILE = "/config.txt";
static const char* CONFIG_TMP = "/config.tmp";

const char* const CAN_BITRATE_NAMES[] = {
  "1000 kbit/s", "500 kbit/s", "250 kbit/s", "200 kbit/s",
  "125 kbit/s", "100 kbit/s", "80 kbit/s", "50 kbit/s",
  "40 kbit/s", "20 kbit/s", "10 kbit/s", "5 kbit/s",
};
const size_t CAN_BITRATE_COUNT = sizeof(CAN_BITRATE_NAMES) / sizeof(CAN_BITRATE_NAMES[0]);

void configCopyStr(char* dst, size_t cap, const String& v) {
  size_t n = 0;
  for (size_t i = 0; i < v.length() && n < cap - 1; i++) {
    char c = v[i];
    if (c == '\r' || c == '\n') continue;
    dst[n++] = c;
  }
  dst[n] = '\0';
}

void configNormalizePrefix(char* prefix, size_t cap) {
  size_t len = strlen(prefix);
  if (len == 0) {
    configCopyStr(prefix, cap, "/heizung/burner/");
    return;
  }
  if (prefix[len - 1] != '/' && len < cap - 1) {
    prefix[len] = '/';
    prefix[len + 1] = '\0';
  }
}

void configDefaults() {
  memset(&cfg, 0, sizeof(cfg));
  configCopyStr(cfg.hostname, sizeof(cfg.hostname), "ESP-burner");
  cfg.mqttPort = 1883;
  configCopyStr(cfg.topicPrefix, sizeof(cfg.topicPrefix), "/heizung/burner/");
  // Same defaults as the former hardcoded values, so a fresh device is still
  // reachable for the first OTA upload. Change both in the web interface.
  configCopyStr(cfg.otaPass, sizeof(cfg.otaPass), "Donn1EfBu");
  configCopyStr(cfg.webPass, sizeof(cfg.webPass), "admin");
  cfg.canBitrateIdx = 7;  // 50 kbit/s
}

bool configHasWifi() {
  return cfg.wifiSsid[0] != '\0';
}

static void applyKey(const String& key, const String& val) {
  if (key == "wifi_ssid") configCopyStr(cfg.wifiSsid, sizeof(cfg.wifiSsid), val);
  else if (key == "wifi_pass") configCopyStr(cfg.wifiPass, sizeof(cfg.wifiPass), val);
  else if (key == "hostname") configCopyStr(cfg.hostname, sizeof(cfg.hostname), val);
  else if (key == "mqtt_server") configCopyStr(cfg.mqttServer, sizeof(cfg.mqttServer), val);
  else if (key == "mqtt_port") {
    long p = val.toInt();
    if (p > 0 && p < 65536) cfg.mqttPort = (uint16_t)p;
  }
  else if (key == "mqtt_user") configCopyStr(cfg.mqttUser, sizeof(cfg.mqttUser), val);
  else if (key == "mqtt_pass") configCopyStr(cfg.mqttPass, sizeof(cfg.mqttPass), val);
  else if (key == "topic_prefix") configCopyStr(cfg.topicPrefix, sizeof(cfg.topicPrefix), val);
  else if (key == "ota_pass") configCopyStr(cfg.otaPass, sizeof(cfg.otaPass), val);
  else if (key == "web_pass") configCopyStr(cfg.webPass, sizeof(cfg.webPass), val);
  else if (key == "can_bitrate") {
    long i = val.toInt();
    if (i >= 0 && (size_t)i < CAN_BITRATE_COUNT) cfg.canBitrateIdx = (uint8_t)i;
  }
}

static bool mountFs() {
  if (LittleFS.begin()) return true;
  Serial.println("LittleFS mount failed, formatting");
  LittleFS.format();
  return LittleFS.begin();
}

bool configLoad() {
  configDefaults();
  if (!mountFs()) return false;
  File f = LittleFS.open(CONFIG_FILE, "r");
  if (!f) return false;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    if (line.endsWith("\r")) line.remove(line.length() - 1);
    int eq = line.indexOf('=');
    if (eq <= 0) continue;
    applyKey(line.substring(0, eq), line.substring(eq + 1));
  }
  f.close();
  configNormalizePrefix(cfg.topicPrefix, sizeof(cfg.topicPrefix));
  return true;
}

bool configSave() {
  if (!mountFs()) return false;
  configNormalizePrefix(cfg.topicPrefix, sizeof(cfg.topicPrefix));
  File f = LittleFS.open(CONFIG_TMP, "w");
  if (!f) return false;
  String s;
  s.reserve(512);
  s += "wifi_ssid="; s += cfg.wifiSsid; s += '\n';
  s += "wifi_pass="; s += cfg.wifiPass; s += '\n';
  s += "hostname="; s += cfg.hostname; s += '\n';
  s += "mqtt_server="; s += cfg.mqttServer; s += '\n';
  s += "mqtt_port="; s += cfg.mqttPort; s += '\n';
  s += "mqtt_user="; s += cfg.mqttUser; s += '\n';
  s += "mqtt_pass="; s += cfg.mqttPass; s += '\n';
  s += "topic_prefix="; s += cfg.topicPrefix; s += '\n';
  s += "ota_pass="; s += cfg.otaPass; s += '\n';
  s += "web_pass="; s += cfg.webPass; s += '\n';
  s += "can_bitrate="; s += cfg.canBitrateIdx; s += '\n';
  size_t written = f.write((const uint8_t*)s.c_str(), s.length());
  f.close();
  if (written != s.length()) {
    LittleFS.remove(CONFIG_TMP);
    return false;
  }
  LittleFS.remove(CONFIG_FILE);
  return LittleFS.rename(CONFIG_TMP, CONFIG_FILE);
}

void configReset() {
  if (mountFs()) {
    LittleFS.remove(CONFIG_FILE);
    LittleFS.remove(CONFIG_TMP);
  }
}

void buildTopic(char* dst, size_t cap, const char* suffix) {
  snprintf(dst, cap, "%s%s", cfg.topicPrefix, suffix);
}
