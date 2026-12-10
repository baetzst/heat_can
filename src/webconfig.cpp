#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <DNSServer.h>
#include <Updater.h>

#include "common.h"
#include "config.h"
#include "webconfig.h"
#include "canlog.h"
#include "decoder.h"
#include "logamaticCan.h"
#include "version.h"

// Web interface: Status (public), CAN log (public), Settings and Firmware (password).
// Pages are rendered on the device; text is German or English depending on the
// browser's Accept-Language header.

extern volatile bool outState[2];   // main.cpp
extern int inState[2];             // main.cpp (-1 = unknown)

static ESP8266WebServer server(80);
static DNSServer dns;
static bool portal = false;
static unsigned long restartAt = 0;
static unsigned long lastApClient = 0;
static char sessionToken[17] = "";   // empty = nobody logged in
static unsigned long sessionLast = 0;
static bool updateAllowed = false;
static bool de = false;              // language of the current request

static const char* DEFAULT_WEB_PASS = "admin";
static const unsigned long PORTAL_LEAVE_MS = 120000;    // STA ok, nobody on the AP -> close AP
static const unsigned long PORTAL_RESTART_MS = 300000;  // STA still down, nobody on the AP -> retry via reboot
static const unsigned long SESSION_IDLE_MS = 30UL * 60UL * 1000UL;

#define L(d, e) (de ? (d) : (e))

// ---------------------------------------------------------------- style
static const char CSS[] PROGMEM =
  "body{background:#f8f9fa;color:#212529;font:16px/1.5 -apple-system,'Segoe UI',Roboto,Helvetica,Arial,sans-serif;margin:0}"
  ".wrap{max-width:600px;margin:0 auto;padding:0 12px 24px}"
  "nav{background:#007bff;border-radius:.25rem;margin:16px 0;padding:6px 12px;display:flex;flex-wrap:wrap;align-items:center}"
  "nav h1{color:#fff;font-size:1.25rem;font-weight:700;margin:0 14px 0 0}"
  "nav a{color:rgba(255,255,255,.7);text-decoration:none;padding:.5rem .6rem}"
  "nav a.on,nav a:hover{color:#fff}nav .r{margin:0 0 0 auto}"
  ".card{background:#fff;border:1px solid rgba(0,0,0,.125);border-radius:.25rem;margin-bottom:16px}"
  ".card h6{margin:0;background:#6c757d;color:#fff;padding:.7rem 1.25rem;font-size:1rem;font-weight:500;border-radius:.2rem .2rem 0 0}"
  ".card .b{padding:1.25rem 1.25rem .25rem}"
  ".row{display:flex;flex-wrap:wrap;align-items:center;margin-bottom:1rem}"
  ".row>label{flex:0 0 33%;padding-right:12px;box-sizing:border-box}"
  ".row .v{flex:1 1 0;min-width:0}"
  "input,select{width:100%;box-sizing:border-box;height:calc(1.5em + .75rem + 2px);padding:.375rem .75rem;font:inherit;"
  "border:1px solid #ced4da;border-radius:.25rem;background:#fff}"
  "input:disabled{background:#e9ecef}input[type=checkbox]{width:auto;height:auto;margin-right:.5rem}"
  ".ck{display:block}"
  ".btn{display:inline-block;padding:.375rem .75rem;font:inherit;color:#fff;background:#007bff;border:1px solid #007bff;"
  "border-radius:.25rem;cursor:pointer;margin:0 .5rem 1rem 0}"
  ".btn.o{background:transparent;border-color:rgba(255,255,255,.6);padding:.2rem .5rem;font-size:.875rem;margin:0}"
  ".btn.g{background:#6c757d;border-color:#6c757d}.btn.x{background:#dc3545;border-color:#dc3545}"
  ".btn.w{display:block;width:100%;margin-right:0}.btn:disabled{opacity:.6}"
  ".alert{padding:.75rem 1.25rem;border-radius:.25rem;margin-bottom:1rem}"
  ".ok{background:#d4edda;color:#155724}.er{background:#f8d7da;color:#721c24}.wa{background:#fff3cd;color:#856404}"
  ".bar{position:relative;height:calc(1.5em + .75rem + 2px);background:#e9ecef;border:1px solid #ced4da;border-radius:.25rem;overflow:hidden}"
  ".bar i{display:block;height:100%;background:#007bff}"
  ".bar span{position:absolute;left:0;right:0;top:0;line-height:calc(1.5em + .75rem);text-align:center;color:#212529}"
  "pre{background:#111;color:#ddd;padding:.5rem;height:55vh;overflow:auto;font-size:.8rem;margin:0 0 1rem}"
  "small{color:#6c757d}"
  ".t{width:100%;border-collapse:collapse;margin-bottom:1rem}.t td{padding:.3rem 0;border-bottom:1px solid #eee;vertical-align:top}"
  ".t td+td{text-align:right;padding-left:12px;word-break:break-word}"
  "@media(max-width:576px){.row>label{flex:0 0 100%;margin-bottom:.3rem}.row .v{flex:0 0 100%}}";

// ---------------------------------------------------------------- helpers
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

static void initLang() {
  de = false;
  if (server.hasHeader("Accept-Language")) {
    de = server.header("Accept-Language").substring(0, 2).equalsIgnoreCase("de");
  }
}

static bool isAuthed() {
  if (sessionToken[0] == '\0' || !server.hasHeader("Cookie")) return false;
  if (millis() - sessionLast > SESSION_IDLE_MS) {
    sessionToken[0] = '\0';
    return false;
  }
  String want = String("sid=") + sessionToken;
  if (server.header("Cookie").indexOf(want) < 0) return false;
  sessionLast = millis();
  return true;
}

static void redirectTo(const char* url) {
  server.sendHeader("Location", url, true);
  server.send(302, "text/plain", "");
}

// For POST handlers: unauthenticated clients are sent to the login.
static bool authOk() {
  if (isAuthed()) return true;
  redirectTo("/settings");
  return false;
}

static void navLink(String& p, const char* href, const char* text, bool on) {
  p += F("<a href=\""); p += href; p += '"';
  if (on) p += F(" class=\"on\"");
  p += '>'; p += text; p += F("</a>");
}

static void head(String& p, const char* tab) {
  p += F("<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
         "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">");
  p += F("<title>"); p += esc(cfg.hostname);
  p += F("</title><link rel=\"stylesheet\" href=\"/s.css?v="); p += FW_VERSION;
  p += F("\"></head><body><div class=\"wrap\"><nav><h1>");
  p += esc(cfg.hostname);
  p += F("</h1>");
  navLink(p, "/", "Status", strcmp(tab, "status") == 0);
  navLink(p, "/settings", L("Einstellungen", "Settings"), strcmp(tab, "settings") == 0);
  navLink(p, "/firmware", "Firmware", strcmp(tab, "firmware") == 0);
  navLink(p, "/values", L("Werte", "Values"), strcmp(tab, "values") == 0);
  navLink(p, "/log", "CAN-Log", strcmp(tab, "log") == 0);
  if (isAuthed()) {
    p += F("<form method=\"POST\" action=\"/logout\" class=\"r\"><button class=\"btn o\">");
    p += L("Abmelden", "Logout");
    p += F("</button></form>");
  }
  p += F("</nav>");
}

static void sendPage(String& p) {
  p += F("</div></body></html>");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html", p);
}

static void cardOpen(String& p, const char* title) {
  p += F("<div class=\"card\"><h6>"); p += title; p += F("</h6><div class=\"b\">");
}
static void cardClose(String& p) { p += F("</div></div>"); }

// kind: ok | er | wa ; html must already be safe
static void alertBox(String& p, const char* kind, const String& html) {
  p += F("<div class=\"alert "); p += kind; p += F("\">"); p += html; p += F("</div>");
}

static void rowOpen(String& p, const char* label) {
  p += F("<div class=\"row\"><label>"); p += label; p += F("</label><div class=\"v\">");
}
static void rowClose(String& p) { p += F("</div></div>"); }

static void rowRO(String& p, const char* label, const String& val, const char* id = nullptr) {
  rowOpen(p, label);
  p += F("<input type=\"text\" disabled");
  if (id) { p += F(" id=\""); p += id; p += '"'; }
  p += F(" value=\""); p += esc(val); p += F("\">");
  rowClose(p);
}

static void rowIn(String& p, const char* label, const char* name, const String& val,
                  const char* type = "text", int maxlen = 64, const char* placeholder = nullptr) {
  rowOpen(p, label);
  p += F("<input type=\""); p += type; p += F("\" name=\""); p += name;
  p += F("\" maxlength=\""); p += maxlen; p += F("\" value=\""); p += esc(val); p += '"';
  if (placeholder) { p += F(" placeholder=\""); p += placeholder; p += '"'; }
  if (strcmp(type, "password") == 0) p += F(" autocomplete=\"new-password\"");
  p += '>';
  rowClose(p);
}

static void rowCheck(String& p, const char* name, const char* text, bool checked = false) {
  p += F("<div class=\"row\"><label></label><div class=\"v\"><label class=\"ck\"><input type=\"checkbox\" name=\"");
  p += name; p += F("\" value=\"1\""); if (checked) p += F(" checked"); p += F(">"); p += text; p += F("</label></div></div>");
}

// Bar with ids <id>_i (fill) and <id>_t (text) so the live status can update it.
static void rowBar(String& p, const char* label, const char* id, int percent, const String& text) {
  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;
  rowOpen(p, label);
  p += F("<div class=\"bar\"><i id=\""); p += id; p += F("_i\" style=\"width:"); p += percent;
  p += F("%\"></i><span id=\""); p += id; p += F("_t\">"); p += esc(text); p += F("</span></div>");
  rowClose(p);
}

// Waits until the device answers again after a reboot, then opens the status page.
static const char RELOAD_JS[] PROGMEM =
  "<script>setTimeout(function w(){fetch('/',{cache:'no-store'}).then(function(){location.href='/'})"
  ".catch(function(){setTimeout(w,2000)})},6000)</script>";

static void messagePage(const char* tab, const char* kind, const String& html, bool waitReboot) {
  String p;
  head(p, tab);
  alertBox(p, kind, html);
  if (waitReboot) p += FPSTR(RELOAD_JS);
  sendPage(p);
}

static String uptimeStr() {
  unsigned long s = millis() / 1000;
  char b[40];
  snprintf(b, sizeof(b), "%lud %luh %lum %lus", s / 86400, (s / 3600) % 24, (s / 60) % 60, s % 60);
  return String(b);
}

// ---------------------------------------------------------------- login
static void loginPage(const char* tab, const char* next) {
  String p;
  head(p, tab);
  cardOpen(p, L("Anmeldung", "Login"));
  p += F("<form method=\"POST\" action=\"/login\"><input type=\"hidden\" name=\"next\" value=\"");
  p += next; p += F("\">");
  if (server.hasArg("err")) alertBox(p, "er", L("Falsches Passwort.", "Wrong password."));
  if (strcmp(cfg.webPass, DEFAULT_WEB_PASS) == 0) {
    alertBox(p, "wa", de ? F("Standardpasswort: <b>admin</b>. Bitte nach der Anmeldung &auml;ndern.")
                         : F("Default password: <b>admin</b>. Please change it after logging in."));
  }
  rowOpen(p, L("Passwort", "Password"));
  p += F("<input type=\"password\" name=\"pw\" autofocus>");
  rowClose(p);
  p += F("<button class=\"btn w\" type=\"submit\">");
  p += L("Anmelden", "Login");
  p += F("</button></form><p><small>");
  p += L("Passwort vergessen? Den RST-Taster am Ger&auml;t 5&times; schnell hintereinander dr&uuml;cken (jeweils innerhalb von 8 Sekunden nach dem letzten Neustart). Danach werden alle Einstellungen gel&ouml;scht und das Passwort ist wieder <b>admin</b>.",
         "Forgot the password? Press the RST button on the device 5 times in a row (each time within 8 seconds of the last restart). All settings are then deleted and the password is <b>admin</b> again.");
  p += F("</small></p>");
  cardClose(p);
  cardOpen(p, L("Neustart", "Reboot"));
  p += F("<form method=\"POST\" action=\"/reboot\"><button class=\"btn g\">");
  p += L("Ger&auml;t neu starten", "Reboot device");
  p += F("</button></form>");
  cardClose(p);
  sendPage(p);
}

static void handleLogin() {
  initLang();
  String next = server.arg("next");
  const char* target = next == "/firmware" ? "/firmware" : "/settings";
  if (server.arg("pw") == String(cfg.webPass)) {
    snprintf(sessionToken, sizeof(sessionToken), "%08x%08x", (unsigned)RANDOM_REG32, (unsigned)RANDOM_REG32);
    sessionLast = millis();
    server.sendHeader("Set-Cookie", String("sid=") + sessionToken + "; Path=/; HttpOnly; SameSite=Strict");
    redirectTo(target);
  } else {
    delay(500);  // slow down guessing
    redirectTo(next == "/firmware" ? "/firmware?err=1" : "/settings?err=1");
  }
}

static void handleLogout() {
  sessionToken[0] = '\0';
  redirectTo("/");
}

// ---------------------------------------------------------------- status
struct StatusVals {
  String up, heap, wifi, ip, sigText, mqtt, in[2], out[2], frames, canerr;
  int sig;   // signal quality in percent
};

static void collectStatus(StatusVals& v) {
  v.up = uptimeStr();
  v.heap = String(ESP.getFreeHeap()) + " B";
  bool sta = WiFi.status() == WL_CONNECTED;
  v.wifi = sta ? WiFi.SSID() : String(L("nicht verbunden", "not connected"));
  v.ip = sta ? WiFi.localIP().toString() : String("-");
  int rssi = WiFi.RSSI();
  v.sig = sta ? 2 * (rssi + 100) : 0;
  if (v.sig < 0) v.sig = 0;
  if (v.sig > 100) v.sig = 100;
  v.sigText = sta ? String(rssi) + " dBm" : String("-");
  if (mqttClient.connected()) v.mqtt = L("verbunden", "connected");
  else v.mqtt = String(L("getrennt", "disconnected")) + " (rc " + mqttClient.state() + ")";
  for (int i = 0; i < 2; i++) {
    String off = L("deaktiviert", "disabled");
    v.in[i] = !cfg.gpioIn[i] ? off : inState[i] < 0 ? String("-") : String(inState[i] ? L("an", "on") : L("aus", "off"));
    v.out[i] = !cfg.gpioOut[i] ? off : String(outState[i] ? L("an", "on") : L("aus", "off"));
  }
  uint32_t rx, tx;
  canLogCounts(rx, tx);
  v.frames = String("RX ") + rx + " / TX " + tx;
  v.canerr = "-";
  if (LogamaticCAN._eflg >= 0) {
    char b[48];
    snprintf(b, sizeof(b), "EFLG %02X, TEC %d, REC %d, ROF %u", LogamaticCAN._eflg, LogamaticCAN._tec,
             LogamaticCAN._rec, LogamaticCAN._recv_overflows);
    v.canerr = b;
  }
}

static String jsonEsc(const String& s) {
  String o;
  o.reserve(s.length() + 4);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((unsigned char)c < 0x20) o += ' ';
    else o += c;
  }
  return o;
}

static void jsonField(String& o, const char* key, const String& val, bool last = false) {
  o += '"'; o += key; o += F("\":\""); o += jsonEsc(val); o += last ? F("\"") : F("\",");
}

static void handleStatusJson() {
  initLang();
  StatusVals v;
  collectStatus(v);
  String o;
  o.reserve(520);
  o += '{';
  jsonField(o, "up", v.up);
  jsonField(o, "heap", v.heap);
  jsonField(o, "wifi", v.wifi);
  jsonField(o, "ip", v.ip);
  o += F("\"sig\":"); o += v.sig; o += ',';
  jsonField(o, "sigt", v.sigText);
  jsonField(o, "mqtt", v.mqtt);
  jsonField(o, "in1", v.in[0]);
  jsonField(o, "in2", v.in[1]);
  jsonField(o, "out1", v.out[0]);
  jsonField(o, "out2", v.out[1]);
  jsonField(o, "frames", v.frames);
  jsonField(o, "canerr", v.canerr, true);
  o += '}';
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", o);
}

// Polls /status.json once a second and fills the fields (input id = JSON key).
static const char STATUS_JS[] PROGMEM = R"JS(<script>
function upd(){
  fetch('/status.json',{cache:'no-store'}).then(function(r){return r.json()}).then(function(d){
    for(var k in d){var e=document.getElementById(k);if(e&&e.tagName=='INPUT')e.value=d[k]}
    document.getElementById('sig_i').style.width=d.sig+'%';
    document.getElementById('sig_t').textContent=d.sigt;
  }).catch(function(){}).then(function(){setTimeout(upd,1000)});
}
upd();
</script>)JS";

static void handleStatus() {
  initLang();
  if (portal && !configHasWifi()) {   // first setup: go straight to the settings
    redirectTo("/settings");
    return;
  }
  StatusVals v;
  collectStatus(v);
  String p;
  p.reserve(4000);
  head(p, "status");

  if (portal) {
    alertBox(p, "wa", L("Setup-Access-Point ist aktiv.", "Setup access point is active."));
  }

  cardOpen(p, L("Ger&auml;t", "Device"));
  String ver = FW_VERSION;
  if (FW_GIT[0]) { ver += " ("; ver += FW_GIT; ver += ')'; }
  rowRO(p, "Version", ver);
  rowRO(p, "Uptime", v.up, "up");
  rowRO(p, L("Freier Speicher", "Free memory"), v.heap, "heap");
  cardClose(p);

  cardOpen(p, L("Netzwerk", "Network"));
  rowRO(p, "Hostname", String(cfg.hostname) + ".local");
  rowRO(p, "WLAN", v.wifi, "wifi");
  rowRO(p, "IP", v.ip, "ip");
  rowBar(p, "Signal", "sig", v.sig, v.sigText);
  rowRO(p, "MQTT", v.mqtt, "mqtt");
  cardClose(p);

  cardOpen(p, L("Heizung", "Heating"));
  rowRO(p, L("CAN-Frames", "CAN frames"), v.frames, "frames");
  rowRO(p, L("CAN-Fehler", "CAN errors"), v.canerr, "canerr");
  cardClose(p);

  if (cfg.gpioIn[0] || cfg.gpioIn[1] || cfg.gpioOut[0] || cfg.gpioOut[1]) {   // disabled pins are not shown
    cardOpen(p, "GPIO");
    if (cfg.gpioIn[0]) rowRO(p, L("Eingang 1 (D2)", "Input 1 (D2)"), v.in[0], "in1");
    if (cfg.gpioIn[1]) rowRO(p, L("Eingang 2 (D3)", "Input 2 (D3)"), v.in[1], "in2");
    if (cfg.gpioOut[0]) rowRO(p, L("Ausgang 1 (D4)", "Output 1 (D4)"), v.out[0], "out1");
    if (cfg.gpioOut[1]) rowRO(p, L("Ausgang 2 (D0)", "Output 2 (D0)"), v.out[1], "out2");
    cardClose(p);
  }
  p += FPSTR(STATUS_JS);
  sendPage(p);
}

// ---------------------------------------------------------------- settings
static void settingsPage(const Config& c, const String& alertHtml, const char* alertKind) {
  if (!isAuthed()) {
    loginPage("settings", "/settings");
    return;
  }
  String p;
  p.reserve(6000);
  head(p, "settings");
  if (alertHtml.length()) alertBox(p, alertKind, alertHtml);

  const char* keep = L("(unver\xC3\xA4ndert)", "(unchanged)");
  p += F("<form method=\"POST\" action=\"/save\">");

  cardOpen(p, "WLAN");
  rowIn(p, "SSID", "ssid", c.wifiSsid, "text", 32);
  rowIn(p, L("Passwort", "Password"), "wpass", "", "password", 63, c.wifiPass[0] ? keep : nullptr);
  rowCheck(p, "clearwpass", L("Offenes Netz (Passwort l\xC3\xB6schen)", "Open network (clear password)"));
  rowIn(p, "Hostname", "hostname", c.hostname, "text", 32);
  cardClose(p);

  cardOpen(p, "MQTT");
  rowIn(p, "Broker", "mserver", c.mqttServer, "text", 64);
  rowIn(p, "Port", "mport", String(c.mqttPort), "number", 5);
  rowIn(p, L("Benutzer", "User"), "muser", c.mqttUser, "text", 32);
  rowIn(p, L("Passwort", "Password"), "mpass", "", "password", 64, c.mqttPass[0] ? keep : nullptr);
  rowCheck(p, "clearmpass", L("Passwort l\xC3\xB6schen", "Clear password"));
  rowIn(p, L("Topic-Pr\xC3\xA4""fix", "Topic prefix"), "prefix", c.topicPrefix, "text", 62);
  cardClose(p);

  cardOpen(p, L("MQTT-Daten", "MQTT data"));
  rowCheck(p, "raw", L("Rohframes senden (&lt;prefix&gt;can/raw/recv)", "Publish raw frames (&lt;prefix&gt;can/raw/recv)"), c.raw);
  rowCheck(p, "decode", L("Dekodierte Werte einzeln senden (&lt;prefix&gt;data/...)", "Publish decoded values individually (&lt;prefix&gt;data/...)"), c.decode);
  rowCheck(p, "hadisc", L("Home Assistant Discovery (braucht dekodierte Werte)", "Home Assistant discovery (needs decoded values)"), c.haDisc);
  rowIn(p, L("Discovery-Pr\xC3\xA4""fix", "Discovery prefix"), "haprefix", c.haPrefix, "text", 32);
  cardClose(p);

  cardOpen(p, "GPIO");
  rowCheck(p, "gin1", L("Eingang 1 aktiv (D2, &lt;prefix&gt;status/in1)", "Input 1 enabled (D2, &lt;prefix&gt;status/in1)"), c.gpioIn[0]);
  rowCheck(p, "gin2", L("Eingang 2 aktiv (D3, &lt;prefix&gt;status/in2)", "Input 2 enabled (D3, &lt;prefix&gt;status/in2)"), c.gpioIn[1]);
  rowCheck(p, "gout1", L("Ausgang 1 aktiv (D4, &lt;prefix&gt;cmd/out1)", "Output 1 enabled (D4, &lt;prefix&gt;cmd/out1)"), c.gpioOut[0]);
  rowCheck(p, "gout2", L("Ausgang 2 aktiv (D0, &lt;prefix&gt;cmd/out2)", "Output 2 enabled (D0, &lt;prefix&gt;cmd/out2)"), c.gpioOut[1]);
  cardClose(p);

  cardOpen(p, L("Sicherheit", "Security"));
  rowIn(p, L("Neues Passwort", "New password"), "web", "", "password", 32, keep);
  rowIn(p, L("Wiederholen", "Repeat"), "web2", "", "password", 32);
  rowIn(p, "OTA", "ota", "", "password", 32, keep);
  cardClose(p);

  p += F("<button class=\"btn w\" type=\"submit\">");
  p += L("Speichern &amp; Neustart", "Save &amp; reboot");
  p += F("</button></form><div style=\"height:16px\"></div>");

  cardOpen(p, L("Wartung", "Maintenance"));
  p += F("<form method=\"POST\" action=\"/reboot\" style=\"display:inline\"><button class=\"btn g\">");
  p += L("Neu starten", "Reboot");
  p += F("</button></form><form method=\"POST\" action=\"/reset\" style=\"display:inline\" onsubmit=\"return confirm('");
  p += L("Alle Einstellungen zur\xC3\xBC""cksetzen?", "Reset all settings?");
  p += F("')\"><button class=\"btn x\">");
  p += L("Werkseinstellungen", "Factory reset");
  p += F("</button></form>");
  cardClose(p);
  sendPage(p);
}

static void handleSettings() {
  initLang();
  settingsPage(cfg, server.hasArg("err") ? String(L("Falsches Passwort.", "Wrong password.")) : String(""), "er");
}

static void handleSave() {
  initLang();
  if (!authOk()) return;
  Config n = cfg;
  const char* msg = nullptr;

  String ssid = server.arg("ssid");
  if (ssid.length() < 1 || ssid.length() > 32) msg = L("SSID muss 1-32 Zeichen lang sein.", "SSID must be 1-32 characters.");
  configCopyStr(n.wifiSsid, sizeof(n.wifiSsid), ssid);

  if (server.arg("clearwpass") == "1") {
    n.wifiPass[0] = '\0';
  } else if (server.arg("wpass").length() > 0) {
    size_t l = server.arg("wpass").length();
    if (l < 8 || l > 63) msg = L("WLAN-Passwort muss 8-63 Zeichen lang sein.", "WiFi password must be 8-63 characters.");
    configCopyStr(n.wifiPass, sizeof(n.wifiPass), server.arg("wpass"));
  }

  String host = server.arg("hostname");
  bool hostOk = host.length() >= 1 && host.length() <= 32;
  for (size_t i = 0; hostOk && i < host.length(); i++) {
    if (!(isalnum((unsigned char)host[i]) || host[i] == '-')) hostOk = false;
  }
  if (!hostOk) msg = L("Hostname: 1-32 Zeichen, nur Buchstaben, Ziffern und '-'.", "Hostname: 1-32 characters, only letters, digits and '-'.");
  configCopyStr(n.hostname, sizeof(n.hostname), host);

  configCopyStr(n.mqttServer, sizeof(n.mqttServer), server.arg("mserver"));
  long port = server.arg("mport").toInt();
  if (port < 1 || port > 65535) msg = L("MQTT-Port muss 1-65535 sein.", "MQTT port must be 1-65535.");
  else n.mqttPort = (uint16_t)port;
  configCopyStr(n.mqttUser, sizeof(n.mqttUser), server.arg("muser"));
  if (server.arg("clearmpass") == "1") {
    n.mqttPass[0] = '\0';
  } else if (server.arg("mpass").length() > 0) {
    configCopyStr(n.mqttPass, sizeof(n.mqttPass), server.arg("mpass"));
  }
  configCopyStr(n.topicPrefix, sizeof(n.topicPrefix), server.arg("prefix"));
  configNormalizePrefix(n.topicPrefix, sizeof(n.topicPrefix));

  n.raw = server.arg("raw") == "1";
  n.decode = server.arg("decode") == "1";
  n.haDisc = server.arg("hadisc") == "1";
  n.gpioIn[0] = server.arg("gin1") == "1";
  n.gpioIn[1] = server.arg("gin2") == "1";
  n.gpioOut[0] = server.arg("gout1") == "1";
  n.gpioOut[1] = server.arg("gout2") == "1";
  configCopyStr(n.haPrefix, sizeof(n.haPrefix), server.arg("haprefix"));
  while (strlen(n.haPrefix) > 0 && n.haPrefix[strlen(n.haPrefix) - 1] == '/') n.haPrefix[strlen(n.haPrefix) - 1] = '\0';
  if (n.haPrefix[0] == '\0') configCopyStr(n.haPrefix, sizeof(n.haPrefix), "homeassistant");

  if (server.arg("ota").length() > 0) configCopyStr(n.otaPass, sizeof(n.otaPass), server.arg("ota"));
  if (server.arg("web").length() > 0) {
    if (server.arg("web").length() < 4) msg = L("Web-Passwort: mindestens 4 Zeichen.", "Web password: at least 4 characters.");
    else if (server.arg("web") != server.arg("web2")) msg = L("Die Passw\xC3\xB6rter stimmen nicht \xC3\xBC""berein.", "The passwords do not match.");
    configCopyStr(n.webPass, sizeof(n.webPass), server.arg("web"));
  }

  if (msg) {
    settingsPage(n, esc(msg), "er");
    return;
  }

  Config old = cfg;
  cfg = n;
  if (!configSave()) {
    cfg = old;
    settingsPage(cfg, L("Speichern im Flash fehlgeschlagen. Nichts wurde ge\xC3\xA4ndert.", "Saving to flash failed. Nothing was changed."), "er");
    return;
  }
  messagePage("settings", "ok",
              de ? F("Gespeichert. Das Ger&auml;t startet neu &hellip; (Ist das WLAN falsch, erscheint wieder der Setup-Access-Point.)")
                 : F("Saved. Rebooting &hellip; (If the WiFi data is wrong, the setup access point comes up again.)"),
              true);
  restartAt = millis() + 1500;
}

static void handleReboot() {
  initLang();
  // no login needed on purpose: a plain restart is harmless and helps when the device hangs
  messagePage("settings", "ok", L("Neustart &hellip;", "Rebooting &hellip;"), true);
  restartAt = millis() + 1500;
}

static void handleReset() {
  initLang();
  if (!authOk()) return;
  configReset();
  messagePage("settings", "ok",
              de ? F("Alle Einstellungen gel&ouml;scht. Neustart im Setup-Modus (Standardpasswort: admin) &hellip;")
                 : F("All settings deleted. Rebooting into setup mode (default password: admin) &hellip;"),
              true);
  restartAt = millis() + 1500;
}

// ---------------------------------------------------------------- firmware
static const char FW_JS[] PROGMEM = R"JS(
function $(i){return document.getElementById(i)}
var asset=null,busy=false,f=$('f'),go=$('go'),pb=$('pb'),pi=$('pi'),pt=$('pt'),msg=$('msg'),lat=$('latest'),upd=$('upd');
function show(k,t){msg.innerHTML='<div class="alert '+k+'">'+t+'</div>'}
function wait(){setTimeout(function w(){fetch('/',{cache:'no-store'}).then(function(){location.href='/'}).catch(function(){setTimeout(w,2000)})},6000)}
function free(){busy=false;go.disabled=false;var b=$('inst');if(b)b.disabled=false}
function send(blob,name){
  var x=new XMLHttpRequest(),d=new FormData();
  d.append('firmware',blob,name);
  busy=true;go.disabled=true;pb.style.display='block';pi.style.width='0';pt.textContent='';msg.innerHTML='';
  x.upload.onprogress=function(e){if(e.lengthComputable){var q=Math.round(e.loaded*100/e.total);pi.style.width=q+'%';pt.textContent=q+'%'}};
  x.onload=function(){if(x.status==200){show('ok',T.ok);wait()}else{free();show('er',x.status==401?T.sess:x.responseText)}};
  x.onerror=function(){free();show('er',T.conn)};
  x.open('POST','/update');x.send(d);
}
go.onclick=function(){if(!f.files.length||busy)return;send(f.files[0],f.files[0].name)};
function vnum(v){return v.replace(/^v/,'').split('.').map(Number)}
function newer(cur,v){var a=vnum(cur),b=vnum(v);for(var i=0;i<3;i++){var x=a[i]||0,y=b[i]||0;if(x!=y)return y>x}return /-/.test(cur)&&!/-/.test(v)}
// GitHub release assets cannot be fetched by browsers (no CORS on the download host), so the
// release workflow also publishes the .bin to the "firmware" branch, served with CORS enabled.
function install(){
  if(busy)return;busy=true;go.disabled=true;$('inst').disabled=true;show('wa',T.dl);
  var urls=['https://raw.githubusercontent.com/'+REPO+'/firmware/'+asset.name,
            'https://cdn.jsdelivr.net/gh/'+REPO+'@firmware/'+asset.name];
  (function next(i){
    if(i>=urls.length){free();show('er',T.dlfail+' <a href="'+asset.browser_download_url+'" target="_blank">'+asset.name+'</a>');return}
    fetch(urls[i],{cache:'no-store'}).then(function(r){if(!r.ok)throw 0;return r.blob()}).then(function(b){
      if(b.size!=asset.size)throw 0;
      busy=false;send(b,asset.name);
    }).catch(function(){next(i+1)});
  })(0);
}
if(/^[0-9]/.test(CUR)){
  fetch('https://api.github.com/repos/'+REPO+'/releases/latest').then(function(r){if(!r.ok)throw 0;return r.json()}).then(function(j){
    var v=(j.tag_name||'').replace(/^v/,'');
    for(var i=0;j.assets&&i<j.assets.length;i++){if(/^(logamatic_mqtt|heat_can)_.*\.bin$/.test(j.assets[i].name)){asset=j.assets[i];break}}
    if(asset&&newer(CUR,v)){
      lat.value=v+' ('+T.isnew+')';
      upd.innerHTML='<div class="alert wa">'+T.avail+' <b>'+v+'</b> &ndash; <a href="'+j.html_url+'" target="_blank">'+T.notes+'</a></div>'
        +'<button class="btn w" id="inst">'+T.install+'</button>';
      $('inst').onclick=install;
    }else lat.value=v+' ('+T.cur+')';
  }).catch(function(){lat.value=T.nocheck});
}else lat.value='-';
)JS";

static void handleFirmware() {
  initLang();
  if (!isAuthed()) {
    loginPage("firmware", "/firmware");
    return;
  }
  String p;
  p.reserve(5000);
  head(p, "firmware");
  cardOpen(p, "Firmware");
  rowRO(p, L("Installierte Version", "Installed version"), FW_VERSION);
  String build = String(__DATE__) + " " + __TIME__;
  if (FW_GIT[0]) { build += " ("; build += FW_GIT; build += ')'; }
  rowRO(p, "Build", build);
  rowRO(p, L("Neueste Version", "Latest version"), L("pr\xC3\xBC""fe \xE2\x80\xA6", "checking \xE2\x80\xA6"), "latest");
  p += F("<div id=\"upd\"></div>");
  rowOpen(p, L("Update-Datei", "Update file"));
  p += F("<input type=\"file\" id=\"f\" accept=\".bin\">");
  rowClose(p);
  p += F("<div id=\"pb\" class=\"bar\" style=\"display:none;margin-bottom:1rem\"><i id=\"pi\" style=\"width:0\"></i><span id=\"pt\"></span></div>"
         "<div id=\"msg\"></div>"
         "<button class=\"btn w\" id=\"go\">");
  p += L("Hochladen &amp; Flashen", "Upload &amp; flash");
  p += F("</button>");
  cardClose(p);

  p += F("<script>var CUR='"); p += FW_VERSION;
  p += F("',REPO='"); p += FW_REPO;
  p += F("',T={ok:'"); p += L("Update erfolgreich. Das Ger&auml;t startet neu &hellip;", "Update successful. Rebooting &hellip;");
  p += F("',sess:'"); p += L("Sitzung abgelaufen, bitte neu anmelden.", "Session expired, please log in again.");
  p += F("',conn:'"); p += L("Verbindungsfehler.", "Connection error.");
  p += F("',avail:'"); p += L("Neue Version verf&uuml;gbar:", "New version available:");
  p += F("',notes:'"); p += L("Release-Hinweise", "Release notes");
  p += F("',install:'"); p += L("Jetzt installieren", "Install now");
  p += F("',dl:'"); p += L("Lade Firmware von GitHub &hellip;", "Downloading firmware from GitHub &hellip;");
  p += F("',dlfail:'"); p += L("Download von GitHub fehlgeschlagen. Datei manuell laden und oben hochladen:", "Download from GitHub failed. Download the file manually and upload it above:");
  p += F("',isnew:'"); p += L("neu", "new");
  p += F("',cur:'"); p += L("aktuell", "up to date");
  p += F("',nocheck:'"); p += L("nicht pr\xC3\xBC""fbar", "check not possible");
  p += F("'};"); p += FPSTR(FW_JS); p += F("</script>");
  sendPage(p);
}

static void handleUpdateDone() {
  if (!isAuthed()) {
    server.send(401, "text/plain", "login required");
    return;
  }
  if (Update.hasError()) {
    server.send(500, "text/plain", String("Update failed (error ") + Update.getError() + "). Nothing was changed.");
  } else {
    server.send(200, "text/plain", "OK");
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

// ---------------------------------------------------------------- CAN log
// ---------------------------------------------------------------- decoded values
struct ValuesCtx {
  String buf;
  char mon[24];
  bool any;
};

static void valuesFlush(ValuesCtx& c, bool force) {
  if (c.buf.length() > (force ? 0 : 900)) {
    server.sendContent(c.buf);
    c.buf = "";
  }
}

static void valuesCb(void* ctx, const char* monitor, const char* name, const char* value) {
  ValuesCtx& c = *(ValuesCtx*)ctx;
  if (strcmp(c.mon, monitor) != 0) {
    if (c.any) c.buf += F("</table></div></div>");
    strlcpy(c.mon, monitor, sizeof(c.mon));
    String title = monitor;
    title.replace('_', ' ');
    c.buf += F("<div class=\"card\"><h6>"); c.buf += esc(title); c.buf += F("</h6><div class=\"b\"><table class=\"t\">");
  }
  c.any = true;
  String n = name;
  n.replace('_', ' ');
  c.buf += F("<tr><td>"); c.buf += esc(n); c.buf += F("</td><td>"); c.buf += esc(String(value)); c.buf += F("</td></tr>");
  valuesFlush(c, false);
}

static void handleValuesData() {
  initLang();
  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/html", "");
  ValuesCtx c;
  c.mon[0] = '\0';
  c.any = false;
  c.buf.reserve(1100);
  decoderEach(valuesCb, &c);
  if (c.any) c.buf += F("</table></div></div>");
  else c.buf += de ? F("<div class=\"card\"><div class=\"b\"><p>Noch keine Daten empfangen. Das Steuerger&auml;t sendet sie zyklisch, das kann einen Moment dauern.</p></div></div>")
                   : F("<div class=\"card\"><div class=\"b\"><p>No data received yet. The controller sends it cyclically, this can take a moment.</p></div></div>");
  valuesFlush(c, true);
  server.sendContent("");
}

static void handleValuesPage() {
  initLang();
  String p;
  p.reserve(1200);
  head(p, "values");
  p += F("<div id=\"vals\"></div><p><small>");
  p += L("Aus den CAN-Frames dekodierte Werte, aktualisiert sich automatisch. Unabh&auml;ngig von den MQTT-Einstellungen.",
         "Values decoded from the CAN frames, updated automatically. Independent of the MQTT settings.");
  p += F("</small></p><script>"
         "var v=document.getElementById('vals');"
         "function poll(){fetch('/values/data',{cache:'no-store'}).then(function(r){return r.text()}).then(function(h){v.innerHTML=h})"
         ".catch(function(){}).then(function(){setTimeout(poll,3000)})}poll();"
         "</script>");
  sendPage(p);
}

static void handleLogPage() {
  initLang();
  String p;
  p.reserve(3500);
  head(p, "log");
  cardOpen(p, "CAN-Log");
  p += F("<p><button class=\"btn g\" id=\"pause\">Pause</button><button class=\"btn g\" id=\"clear\">");
  p += L("Leeren", "Clear");
  p += F("</button><input type=\"text\" id=\"flt\" style=\"width:11em;display:inline-block;vertical-align:top\" placeholder=\"");
  p += L("Filter (ID, RX, TX)", "Filter (ID, RX, TX)");
  p += F("\"></p><pre id=\"out\"></pre><p><small>");
  p += L("Die letzten Frames seit dem Start, nur im RAM. Zeit = Uptime in Sekunden.",
         "Most recent frames since boot, kept in RAM only. Time = uptime in seconds.");
  p += F("</small></p>");
  cardClose(p);
  p += F("<script>"
         "var seq=0,paused=false,lines=[],out=document.getElementById('out'),flt=document.getElementById('flt');"
         "function draw(){var f=flt.value.toLowerCase();var v=f?lines.filter(function(l){return l.toLowerCase().indexOf(f)>=0}):lines;"
         "var atEnd=out.scrollTop+out.clientHeight>=out.scrollHeight-20;out.textContent=v.join('\\n');if(atEnd)out.scrollTop=out.scrollHeight}"
         "document.getElementById('pause').onclick=function(){paused=!paused;this.textContent=paused?'Resume':'Pause'};"
         "document.getElementById('clear').onclick=function(){lines=[];draw()};"
         "flt.oninput=draw;"
         "function poll(){if(paused){setTimeout(poll,1000);return}"
         "fetch('/log/data?since='+seq,{cache:'no-store'}).then(function(r){return r.text()}).then(function(t){"
         "var l=t.split('\\n');seq=parseInt(l[0]);var n=l.slice(1).filter(function(x){return x});"
         "if(n.length){lines=lines.concat(n);if(lines.length>1000)lines=lines.slice(-1000);draw()}"
         "}).catch(function(){}).then(function(){setTimeout(poll,1000)})}"
         "poll();"
         "</script>");
  sendPage(p);
}

static void handleLogData() {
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

// ---------------------------------------------------------------- misc
static void handleCss() {
  server.sendHeader("Cache-Control", "max-age=86400");
  server.send_P(200, "text/css", CSS);
}

static void handleNotFound() {
  if (portal) {
    // captive portal: send everything to the settings page
    redirectTo("http://192.168.4.1/settings");
  } else {
    server.send(404, "text/plain", "Not found");
  }
}

// ESP8266WebServer::collectHeaders() differs between Arduino core versions:
// newer cores take the header names directly, older ones an array plus count.
// Pick whichever compiles.
template <typename S>
static auto collectHeaders2(S& srv, int) -> decltype(srv.collectHeaders("Cookie", "Accept-Language"), void()) {
  srv.collectHeaders("Cookie", "Accept-Language");
}
template <typename S>
static void collectHeaders2(S& srv, long) {
  static const char* keys[] = {"Cookie", "Accept-Language"};
  srv.collectHeaders(keys, 2);
}

static void startPortal() {
  String apName = "logamatic-mqtt-" + String(ESP.getChipId(), HEX);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(apName.c_str());   // open network on purpose: setup mode only, no password to look up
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
  collectHeaders2(server, 0);
  server.on("/", HTTP_GET, handleStatus);
  server.on("/s.css", HTTP_GET, handleCss);
  server.on("/status.json", HTTP_GET, handleStatusJson);
  server.on("/settings", HTTP_GET, handleSettings);
  server.on("/firmware", HTTP_GET, handleFirmware);
  server.on("/log", HTTP_GET, handleLogPage);
  server.on("/values", HTTP_GET, handleValuesPage);
  server.on("/values/data", HTTP_GET, handleValuesData);
  server.on("/log/data", HTTP_GET, handleLogData);
  server.on("/login", HTTP_POST, handleLogin);
  server.on("/logout", HTTP_POST, handleLogout);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/reboot", HTTP_POST, handleReboot);
  server.on("/reset", HTTP_POST, handleReset);
  server.on("/update", HTTP_POST, handleUpdateDone, handleUpdateUpload);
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
