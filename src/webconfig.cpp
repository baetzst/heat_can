#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266HTTPUpdateServer.h>
#include <DNSServer.h>

#include "common.h"
#include "config.h"
#include "webconfig.h"

static ESP8266WebServer server(80);
static ESP8266HTTPUpdateServer httpUpdater;
static DNSServer dns;
static bool portal = false;
static unsigned long restartAt = 0;
static unsigned long lastApClient = 0;

static const unsigned long PORTAL_LEAVE_MS = 120000;    // STA ok, nobody on the AP -> close AP
static const unsigned long PORTAL_RESTART_MS = 300000;  // STA still down, nobody on the AP -> retry via reboot

static String esc(const String& s) {
  String o;
  o.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    switch (c) {
      case '&': o += F("&amp;"); break;
      case '<': o += F("&lt;"); break;
      case '>': o += F("&gt;"); break;
      case '"': o += F("&quot;"); break;
      case '\'': o += F("&#39;"); break;
      default: o += c;
    }
  }
  return o;
}

static bool authOk() {
  if (server.authenticate("admin", cfg.webPass)) return true;
  server.requestAuthentication();
  return false;
}

static void pageHead(String& p) {
  p += F("<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
         "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
         "<title>heat_can</title><style>"
         "body{font-family:sans-serif;max-width:34em;margin:1em auto;padding:0 1em}"
         "fieldset{margin:1em 0}label{display:block;margin:.6em 0 .1em}"
         "input[type=text],input[type=password],input[type=number],select{width:100%;box-sizing:border-box;padding:.3em}"
         "button{padding:.5em 1em;margin:.3em .3em .3em 0}small{color:#666}"
         "table td{padding:.1em .8em .1em 0}"
         "</style></head><body><h2>heat_can</h2>");
}

static void sendMessage(int code, const String& msg) {
  String p;
  pageHead(p);
  p += F("<p>");
  p += esc(msg);
  p += F("</p><p><a href=\"/\">Back</a></p></body></html>");
  server.send(code, "text/html", p);
}

static void handleRoot() {
  if (!authOk()) return;
  String p;
  p.reserve(5000);
  pageHead(p);

  bool sta = WiFi.status() == WL_CONNECTED;
  p += F("<fieldset><legend>Status</legend><table>");
  p += F("<tr><td>WiFi</td><td>");
  if (sta) {
    p += esc(WiFi.SSID()); p += F(" (");
    p += WiFi.localIP().toString(); p += F(", ");
    p += WiFi.RSSI(); p += F(" dBm)");
  } else {
    p += F("not connected");
  }
  p += F("</td></tr><tr><td>MQTT</td><td>");
  if (mqttClient.connected()) p += F("connected");
  else { p += F("disconnected (state "); p += mqttClient.state(); p += ')'; }
  p += F("</td></tr><tr><td>Uptime</td><td>");
  p += millis() / 1000; p += F(" s</td></tr><tr><td>Free heap</td><td>");
  p += ESP.getFreeHeap(); p += F(" bytes</td></tr>");
  if (portal) {
    p += F("<tr><td>Setup AP</td><td>active</td></tr>");
  }
  p += F("</table></fieldset>");

  p += F("<form method=\"POST\" action=\"/save\">");

  p += F("<fieldset><legend>WiFi</legend>"
         "<label>SSID</label><input type=\"text\" name=\"ssid\" maxlength=\"32\" value=\"");
  p += esc(cfg.wifiSsid);
  p += F("\"><label>Password <small>(empty = keep, 8-63 chars)</small></label>"
         "<input type=\"password\" name=\"wpass\" maxlength=\"63\" autocomplete=\"new-password\">"
         "<label><input type=\"checkbox\" name=\"clearwpass\" value=\"1\"> open network (clear password)</label>"
         "<label>Hostname</label><input type=\"text\" name=\"hostname\" maxlength=\"32\" value=\"");
  p += esc(cfg.hostname);
  p += F("\"></fieldset>");

  p += F("<fieldset><legend>MQTT</legend>"
         "<label>Broker</label><input type=\"text\" name=\"mserver\" maxlength=\"64\" value=\"");
  p += esc(cfg.mqttServer);
  p += F("\"><label>Port</label><input type=\"number\" name=\"mport\" min=\"1\" max=\"65535\" value=\"");
  p += cfg.mqttPort;
  p += F("\"><label>User <small>(empty = anonymous)</small></label>"
         "<input type=\"text\" name=\"muser\" maxlength=\"32\" value=\"");
  p += esc(cfg.mqttUser);
  p += F("\"><label>Password <small>(empty = keep)</small></label>"
         "<input type=\"password\" name=\"mpass\" maxlength=\"64\" autocomplete=\"new-password\">"
         "<label><input type=\"checkbox\" name=\"clearmpass\" value=\"1\"> clear MQTT password</label>"
         "<label>Topic prefix</label><input type=\"text\" name=\"prefix\" maxlength=\"62\" value=\"");
  p += esc(cfg.topicPrefix);
  p += F("\"></fieldset>");

  p += F("<fieldset><legend>CAN</legend><label>Bitrate</label><select name=\"can\">");
  for (size_t i = 0; i < CAN_BITRATE_COUNT; i++) {
    p += F("<option value=\""); p += i; p += '"';
    if (i == cfg.canBitrateIdx) p += F(" selected");
    p += '>'; p += CAN_BITRATE_NAMES[i]; p += F("</option>");
  }
  p += F("</select></fieldset>");

  p += F("<fieldset><legend>Passwords</legend>"
         "<label>OTA password <small>(empty = keep)</small></label>"
         "<input type=\"password\" name=\"ota\" maxlength=\"32\" autocomplete=\"new-password\">"
         "<label>Web interface password, user \"admin\" <small>(empty = keep, min. 4 chars)</small></label>"
         "<input type=\"password\" name=\"web\" maxlength=\"32\" autocomplete=\"new-password\">"
         "</fieldset>");

  p += F("<button type=\"submit\">Save &amp; reboot</button></form>"
         "<form method=\"GET\" action=\"/update\" style=\"display:inline\"><button>Firmware update</button></form>"
         "<form method=\"POST\" action=\"/reboot\" style=\"display:inline\"><button>Reboot</button></form>"
         "<form method=\"POST\" action=\"/reset\" style=\"display:inline\" "
         "onsubmit=\"return confirm('Reset all settings to defaults?')\"><button>Factory reset</button></form>"
         "</body></html>");
  server.send(200, "text/html", p);
}

static void handleSave() {
  if (!authOk()) return;
  Config n = cfg;

  String ssid = server.arg("ssid");
  if (ssid.length() < 1 || ssid.length() > 32) return sendMessage(400, "SSID must be 1-32 characters.");
  configCopyStr(n.wifiSsid, sizeof(n.wifiSsid), ssid);

  if (server.arg("clearwpass") == "1") {
    n.wifiPass[0] = '\0';
  } else if (server.arg("wpass").length() > 0) {
    size_t l = server.arg("wpass").length();
    if (l < 8 || l > 63) return sendMessage(400, "WiFi password must be 8-63 characters.");
    configCopyStr(n.wifiPass, sizeof(n.wifiPass), server.arg("wpass"));
  }

  String host = server.arg("hostname");
  if (host.length() < 1 || host.length() > 32) return sendMessage(400, "Hostname must be 1-32 characters.");
  for (size_t i = 0; i < host.length(); i++) {
    char c = host[i];
    if (!(isalnum((unsigned char)c) || c == '-')) return sendMessage(400, "Hostname: only letters, digits and '-'.");
  }
  configCopyStr(n.hostname, sizeof(n.hostname), host);

  configCopyStr(n.mqttServer, sizeof(n.mqttServer), server.arg("mserver"));
  long port = server.arg("mport").toInt();
  if (port < 1 || port > 65535) return sendMessage(400, "MQTT port must be 1-65535.");
  n.mqttPort = (uint16_t)port;
  configCopyStr(n.mqttUser, sizeof(n.mqttUser), server.arg("muser"));
  if (server.arg("clearmpass") == "1") {
    n.mqttPass[0] = '\0';
  } else if (server.arg("mpass").length() > 0) {
    configCopyStr(n.mqttPass, sizeof(n.mqttPass), server.arg("mpass"));
  }
  configCopyStr(n.topicPrefix, sizeof(n.topicPrefix), server.arg("prefix"));
  configNormalizePrefix(n.topicPrefix, sizeof(n.topicPrefix));

  long can = server.arg("can").toInt();
  if (can < 0 || (size_t)can >= CAN_BITRATE_COUNT) return sendMessage(400, "Invalid CAN bitrate.");
  n.canBitrateIdx = (uint8_t)can;

  if (server.arg("ota").length() > 0) configCopyStr(n.otaPass, sizeof(n.otaPass), server.arg("ota"));
  if (server.arg("web").length() > 0) {
    if (server.arg("web").length() < 4) return sendMessage(400, "Web password must be at least 4 characters.");
    configCopyStr(n.webPass, sizeof(n.webPass), server.arg("web"));
  }

  Config old = cfg;
  cfg = n;
  if (!configSave()) {
    cfg = old;
    return sendMessage(500, "Saving to flash failed. Nothing was changed.");
  }
  sendMessage(200, "Saved. Rebooting ... reload this page in a few seconds "
                   "(if the WiFi data is wrong, the setup AP comes up again).");
  restartAt = millis() + 1500;
}

static void handleReboot() {
  if (!authOk()) return;
  sendMessage(200, "Rebooting ...");
  restartAt = millis() + 1500;
}

static void handleReset() {
  if (!authOk()) return;
  configReset();
  sendMessage(200, "All settings deleted. Rebooting into setup mode (default web password: admin) ...");
  restartAt = millis() + 1500;
}

static void handleNotFound() {
  if (portal) {
    // captive portal: send everything to the config page
    server.sendHeader("Location", "http://192.168.4.1/", true);
    server.send(302, "text/plain", "");
  } else {
    server.send(404, "text/plain", "Not found");
  }
}

static void startPortal() {
  String apName = "heat_can-" + String(ESP.getChipId(), HEX);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(apName.c_str(), SETUP_AP_PASSWORD);
  if (configHasWifi()) {
    WiFi.begin(cfg.wifiSsid, cfg.wifiPass);  // keep trying the configured network
  }
  dns.start(53, "*", WiFi.softAPIP());
  portal = true;
  lastApClient = millis();
  Serial.print("Setup AP: ");
  Serial.print(apName);
  Serial.print("  IP ");
  Serial.println(WiFi.softAPIP());
}

static void stopPortal() {
  Serial.println("Closing setup AP");
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  portal = false;
}

void webconfigBegin(bool portalMode) {
  if (portalMode) startPortal();
  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/reboot", HTTP_POST, handleReboot);
  server.on("/reset", HTTP_POST, handleReset);
  server.onNotFound(handleNotFound);
  // Firmware upload (.bin from `pio run`) at /update, same credentials as the config page.
  // Reboots automatically after a successful flash.
  httpUpdater.setup(&server, "/update", "admin", cfg.webPass);
  server.begin();
}

bool webconfigPortalActive() {
  return portal;
}

void webconfigLoop() {
  server.handleClient();
  if (portal) {
    dns.processNextRequest();
    unsigned long now = millis();
    bool sta = WiFi.status() == WL_CONNECTED;
    if (WiFi.softAPgetStationNum() > 0) {
      lastApClient = now;
    } else if (sta && now - lastApClient > PORTAL_LEAVE_MS) {
      stopPortal();
    } else if (!sta && configHasWifi() && now - lastApClient > PORTAL_RESTART_MS) {
      ESP.restart();
    }
  }
  if (restartAt && (long)(millis() - restartAt) >= 0) {
    ESP.restart();
  }
}
