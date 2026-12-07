#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <Updater.h>
#include <DNSServer.h>

#include "common.h"
#include "config.h"
#include "webconfig.h"
#include "canlog.h"

static ESP8266WebServer server(80);
static DNSServer dns;
static bool portal = false;
static unsigned long restartAt = 0;
static unsigned long lastApClient = 0;
static char sessionToken[17] = "";   // empty = nobody logged in
static bool updateAllowed = false;
static const char* DEFAULT_WEB_PASS = "admin";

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

static bool isAuthed() {
  if (sessionToken[0] == '\0' || !server.hasHeader("Cookie")) return false;
  String want = String("sid=") + sessionToken;
  return server.header("Cookie").indexOf(want) >= 0;
}

static void redirectHome() {
  server.sendHeader("Location", "/", true);
  server.send(302, "text/plain", "");
}

// Protected handlers: send unauthenticated clients to the login page.
static bool authOk() {
  if (isAuthed()) return true;
  redirectHome();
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

static void handleLoginPage() {
  String p;
  pageHead(p);
  p += F("<form method=\"POST\" action=\"/login\"><fieldset><legend>Login</legend>");
  if (server.hasArg("err")) p += F("<p><b>Wrong password.</b></p>");
  p += F("<label>Password</label><input type=\"password\" name=\"pw\" autofocus>");
  if (strcmp(cfg.webPass, DEFAULT_WEB_PASS) == 0) {
    p += F("<p><small>Default password: <b>admin</b> &ndash; please change it after logging in.</small></p>");
  }
  p += F("<button type=\"submit\">Login</button></fieldset></form></body></html>");
  server.send(200, "text/html", p);
}

static void handleLogin() {
  if (server.arg("pw") == String(cfg.webPass)) {
    snprintf(sessionToken, sizeof(sessionToken), "%08x%08x", (unsigned)RANDOM_REG32, (unsigned)RANDOM_REG32);
    server.sendHeader("Set-Cookie", String("sid=") + sessionToken + "; Path=/; HttpOnly; SameSite=Strict");
    redirectHome();
  } else {
    delay(500);  // slow down guessing
    server.sendHeader("Location", "/?err=1", true);
    server.send(302, "text/plain", "");
  }
}

static void handleLogout() {
  sessionToken[0] = '\0';
  redirectHome();
}

static void handleRoot() {
  if (!isAuthed()) {
    handleLoginPage();
    return;
  }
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

  p += F("<fieldset><legend>Passwords</legend>"
         "<label>OTA password <small>(empty = keep)</small></label>"
         "<input type=\"password\" name=\"ota\" maxlength=\"32\" autocomplete=\"new-password\">"
         "<label>Web interface password <small>(empty = keep, min. 4 chars)</small></label>"
         "<input type=\"password\" name=\"web\" maxlength=\"32\" autocomplete=\"new-password\">"
         "</fieldset>");

  p += F("<button type=\"submit\">Save &amp; reboot</button></form>"
         "<form method=\"GET\" action=\"/log\" style=\"display:inline\"><button>CAN log</button></form>"
         "<form method=\"GET\" action=\"/update\" style=\"display:inline\"><button>Firmware update</button></form>"
         "<form method=\"POST\" action=\"/logout\" style=\"display:inline\"><button>Log out</button></form>"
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

static void handleLogPage() {
  if (!authOk()) return;
  String p;
  pageHead(p);
  p += F("<p><a href=\"/\">Back</a> &nbsp; <button id=\"pause\">Pause</button>"
         "<button id=\"clear\">Clear</button> <input type=\"text\" id=\"flt\" placeholder=\"filter (e.g. id or RX)\" "
         "style=\"width:12em\"></p>"
         "<pre id=\"out\" style=\"background:#111;color:#ddd;padding:.5em;height:60vh;overflow:auto;font-size:.8em\"></pre>"
         "<small>Last frames since boot, kept in RAM only. Time = uptime in seconds.</small>"
         "<script>"
         "var seq=0,paused=false,lines=[],out=document.getElementById('out'),flt=document.getElementById('flt');"
         "function draw(){var f=flt.value.toLowerCase();var v=f?lines.filter(function(l){return l.toLowerCase().indexOf(f)>=0}):lines;"
         "var atEnd=out.scrollTop+out.clientHeight>=out.scrollHeight-20;out.textContent=v.join('\\n');if(atEnd)out.scrollTop=out.scrollHeight}"
         "document.getElementById('pause').onclick=function(){paused=!paused;this.textContent=paused?'Resume':'Pause'};"
         "document.getElementById('clear').onclick=function(){lines=[];draw()};"
         "flt.oninput=draw;"
         "function poll(){if(paused){setTimeout(poll,1000);return}"
         "fetch('/log/data?since='+seq,{credentials:'same-origin'}).then(function(r){"
         "if(!r.ok){location.href='/';throw 0}return r.text()}).then(function(t){"
         "var l=t.split('\\n');seq=parseInt(l[0]);var n=l.slice(1).filter(function(x){return x});"
         "if(n.length){lines=lines.concat(n);if(lines.length>1000)lines=lines.slice(-1000);draw()}"
         "}).catch(function(){}).then(function(){setTimeout(poll,1000)})}"
         "poll();"
         "</script></body></html>");
  server.send(200, "text/html", p);
}

static void handleLogData() {
  if (!isAuthed()) {
    server.send(401, "text/plain", "login required");
    return;
  }
  uint32_t next = canLogNext();
  uint32_t since = server.arg("since").toInt();
  uint32_t start = since;
  if (start > next || start < canLogOldest()) start = canLogOldest();  // fresh start / reboot / overrun
  uint32_t end = next;
  if (end - start > 60) end = start + 60;   // keep one response small

  String out;
  out.reserve(64 + (end - start) * 44);
  out += end;
  out += '\n';
  char line[64];
  for (uint32_t s = start; s < end; s++) {
    CanLogEntry e;
    if (!canLogGet(s, e)) continue;
    int n = snprintf(line, sizeof(line), "%lu.%03lu %s %lX%s [%u]",
                     (unsigned long)(e.ms / 1000), (unsigned long)(e.ms % 1000),
                     e.tx ? "TX" : "RX", (unsigned long)e.id, e.rtr ? " RTR" : "", e.len);
    for (uint8_t i = 0; i < e.len && n < (int)sizeof(line) - 4; i++) {
      n += snprintf(line + n, sizeof(line) - n, " %02X", e.data[i]);
    }
    out += line;
    out += '\n';
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain", out);
}

static void handleUpdatePage() {
  if (!authOk()) return;
  String p;
  pageHead(p);
  p += F("<form method=\"POST\" action=\"/update\" enctype=\"multipart/form-data\">"
         "<fieldset><legend>Firmware update</legend>"
         "<label>firmware.bin</label><input type=\"file\" name=\"firmware\" accept=\".bin\" required>"
         "<p><button type=\"submit\">Upload &amp; flash</button> <a href=\"/\">Back</a></p>"
         "</fieldset></form></body></html>");
  server.send(200, "text/html", p);
}

static void handleUpdateDone() {
  if (!authOk()) return;
  if (Update.hasError()) {
    sendMessage(500, String("Update failed (error ") + Update.getError() + "). Nothing was changed.");
  } else {
    sendMessage(200, "Update OK. Rebooting ...");
    restartAt = millis() + 1500;
  }
}

static void handleUpdateUpload() {
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    updateAllowed = isAuthed();
    if (!updateAllowed) return;
    WiFiUDP::stopAll();
    uint32_t maxSpace = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
    if (!Update.begin(maxSpace)) Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (updateAllowed && !Update.hasError() && Update.write(up.buf, up.currentSize) != up.currentSize) {
      Update.printError(Serial);
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (updateAllowed && !Update.end(true)) Update.printError(Serial);
    updateAllowed = false;
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    if (updateAllowed) Update.end();
    updateAllowed = false;
  }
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

// ESP8266WebServer::collectHeaders() differs between Arduino core versions:
// newer cores take the header names directly, older ones an array plus count.
// Pick whichever compiles.
template <typename S>
static auto collectCookieHeader(S& srv, int) -> decltype(srv.collectHeaders("Cookie"), void()) {
  srv.collectHeaders("Cookie");
}
template <typename S>
static void collectCookieHeader(S& srv, long) {
  static const char* keys[] = {"Cookie"};
  srv.collectHeaders(keys, 1);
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
  collectCookieHeader(server, 0);
  server.on("/login", HTTP_POST, handleLogin);
  server.on("/logout", HTTP_POST, handleLogout);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/log", HTTP_GET, handleLogPage);
  server.on("/log/data", HTTP_GET, handleLogData);
  server.on("/update", HTTP_GET, handleUpdatePage);
  server.on("/update", HTTP_POST, handleUpdateDone, handleUpdateUpload);
  server.on("/reboot", HTTP_POST, handleReboot);
  server.on("/reset", HTTP_POST, handleReset);
  server.onNotFound(handleNotFound);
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
