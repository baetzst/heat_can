/*
Based on Basic ESP8266 MQTT example and OTA Example
*/
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
#include <WiFiUdp.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>

#include "common.h"
#include "config.h"
#include "version.h"
#include "webconfig.h"
#include "logamaticCan.h"
#include "decoder.h"

// All settings (WiFi, MQTT, passwords, topic prefix, CAN bitrate) come from
// `cfg`, which is stored in flash and edited via the web interface.

const unsigned long ping_interval = 10000;
const unsigned long wifi_connect_timeout = 20000;

// Topics, built from cfg.topicPrefix in setup()
static char topic_status_conn[TOPIC_BUF_SIZE];
static char topic_sub[TOPIC_BUF_SIZE];
static char topic_ping[TOPIC_BUF_SIZE];
static char topic_in[2][TOPIC_BUF_SIZE];          // status/in1, status/in2
static char topic_out_state[2][TOPIC_BUF_SIZE];   // status/out1, status/out2
static char topic_out_cmd[2][TOPIC_BUF_SIZE];     // cmd/out1, cmd/out2
static char topic_version[TOPIC_BUF_SIZE];

static WiFiClient mqttSocket;
PubSubClient mqttClient(mqttSocket);

// Optional GPIOs (enabled on the Settings tab). Inputs are active LOW (pull-up, "1" = pulled to GND);
// outputs idle HIGH, command "1" drives the pin LOW.
volatile bool outState[2] = {false, false};
volatile bool _pubOut[2] = {false, false};
int inState[2] = {-1, -1};   // -1 = unknown

// Set on WiFi disconnect, handled in loop()
static WiFiEventHandler wifiDisconnectHandler;
static volatile bool wifiLost = false;

// mDNS: reachable as <hostname>.local (global MDNS instance; ArduinoOTA runs without mDNS)
static bool mdnsUp = false;

static void mdns_loop() {
  static unsigned long lastTry = 0;
  if (WiFi.status() != WL_CONNECTED) return;
  if (mdnsUp) {
    MDNS.update();
  } else if (millis() - lastTry > 5000) {
    lastTry = millis();
    mdnsUp = MDNS.begin(cfg.hostname);
    if (mdnsUp) {
      MDNS.addService("http", "tcp", 80);
      Serial.print("mDNS: ");
      Serial.print(cfg.hostname);
      Serial.println(".local");
    }
  }
}

const uint8_t PIN_IN[2] = {D2, D3};    // D3 = GPIO0: a switch to GND at power-up enters flash mode
const uint8_t PIN_OUT[2] = {D4, D0};   // D4 = GPIO2 (on-board LED), D0 = GPIO16

static void build_topics() {
  buildTopic(topic_status_conn, sizeof(topic_status_conn), "status/connection");
  buildTopic(topic_sub, sizeof(topic_sub), "cmd/#");
  buildTopic(topic_ping, sizeof(topic_ping), "ping");
  for (int i = 0; i < 2; i++) {
    char s[16];
    snprintf(s, sizeof(s), "status/in%d", i + 1);  buildTopic(topic_in[i], sizeof(topic_in[i]), s);
    snprintf(s, sizeof(s), "status/out%d", i + 1); buildTopic(topic_out_state[i], sizeof(topic_out_state[i]), s);
    snprintf(s, sizeof(s), "cmd/out%d", i + 1);    buildTopic(topic_out_cmd[i], sizeof(topic_out_cmd[i]), s);
  }
  buildTopic(topic_version, sizeof(topic_version), "status/version");
}

static bool decoderPublish(const char* t, const char* p, bool r) { return mqttPublish(t, p, r); }

static void setup_decoder() {
  DecoderConfig d;
  d.decode = cfg.decode;
  d.ha = cfg.decode && cfg.haDisc;
  d.prefix = cfg.topicPrefix;
  d.haPrefix = cfg.haPrefix;
  d.hostname = cfg.hostname;
  d.version = FW_VERSION;
  d.chipId = ESP.getChipId();
  d.availTopic = topic_status_conn;
  for (int i = 0; i < 2; i++) {
    d.inEn[i] = cfg.gpioIn[i];
    d.outEn[i] = cfg.gpioOut[i];
    d.inTopic[i] = topic_in[i];
    d.outStateTopic[i] = topic_out_state[i];
    d.outCmdTopic[i] = topic_out_cmd[i];
  }
  d.publish = decoderPublish;
  decoderInit(d);
}

// Returns true if connected to the configured network within timeoutMs.
bool setup_wifi(unsigned long timeoutMs) {
  WiFi.persistent(false);  // config lives in LittleFS, don't wear the SDK flash area
  WiFi.mode(WIFI_STA);
  WiFi.hostname(cfg.hostname);
  wifiDisconnectHandler = WiFi.onStationModeDisconnected(
    [](const WiFiEventStationModeDisconnected&) { wifiLost = true; });

  if (!configHasWifi()) {
    Serial.println("No WiFi configured");
    return false;
  }

  Serial.println();
  Serial.print("Connecting to ");
  Serial.println(cfg.wifiSsid);
  WiFi.begin(cfg.wifiSsid, cfg.wifiPass);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi connect timeout");
    return false;
  }

  randomSeed(micros());

  Serial.println("WiFi connected");
  Serial.print("IP address: ");
  Serial.println(WiFi.localIP());
  Serial.print("DHCP Hostname: ");
  Serial.println(WiFi.hostname());
  return true;
}

bool mqttPublishRaw(const char* topic, const uint8_t* data, size_t len, bool retain) {
  if (!mqttClient.connected()) {
    return false;
  }
  bool ok = mqttClient.beginPublish(topic, len, retain)
         && mqttClient.write(data, len) == len
         && mqttClient.endPublish();
  if (!ok) {
    // Stream is possibly out of sync -> force a clean reconnect
    Serial.println("MQTT write incomplete -> dropping connection");
    mqttSocket.stop();
  }
  return ok;
}

bool mqttPublish(const char* topic, const char* msg, bool retain) {
  return mqttPublishRaw(topic, (const uint8_t*)msg, strlen(msg), retain);
}

bool mqttPublishSuffix(const char* suffix, const char* msg, bool retain) {
  char topic[TOPIC_BUF_SIZE];
  buildTopic(topic, sizeof(topic), suffix);
  return mqttPublish(topic, msg, retain);
}

static void setup_gpio() {
  for (int i = 0; i < 2; i++) {
    if (cfg.gpioIn[i]) pinMode(PIN_IN[i], INPUT_PULLUP);
    if (cfg.gpioOut[i]) {
      digitalWrite(PIN_OUT[i], HIGH);
      pinMode(PIN_OUT[i], OUTPUT);
      outState[i] = false;
    }
  }
}

void callback(char* topic, byte* payload, unsigned int length) {
  for (int i = 0; i < 2; i++) {
    if (cfg.gpioOut[i] && length > 0 && strcmp(topic, topic_out_cmd[i]) == 0) {
      bool on = (char)payload[0] == '1';
      digitalWrite(PIN_OUT[i], on ? LOW : HIGH);
      outState[i] = on;
      _pubOut[i] = true;
      return;
    }
  }
  decoderMqtt(topic, payload, length);
  LogamaticCAN.mqttRecv(topic, payload, length);
}

bool try_mqtt_reconnect() {
  static unsigned long lasttry = 0;
  // Loop until we're reconnected
  if (mqttClient.connected()) {
    return true;
  }
  if (WiFi.status() != WL_CONNECTED || cfg.mqttServer[0] == '\0') {
    return false;  // nothing to connect to (yet)
  }
  unsigned long now = millis();
  if (now - lasttry < 200) {
    // wait a little longer ..
    return false;
  }
  lasttry = now;
  Serial.print("Attempting MQTT connection...");
  // Attempt to connect
  const char* user = cfg.mqttUser[0] ? cfg.mqttUser : NULL;
  const char* pass = (user && cfg.mqttPass[0]) ? cfg.mqttPass : NULL;
  if (mqttClient.connect(cfg.hostname, user, pass, topic_status_conn, 0, true, "Offline")) {
    Serial.println("connected");
    // Once connected, publish an announcement...
    mqttClient.publish(topic_status_conn, "Online, HELLO", true);
    mqttClient.publish(topic_version, FW_VERSION, true);
    // ... and resubscribe
    mqttClient.subscribe(topic_sub);
    mqttClient.subscribe(LogamaticCAN.send_topic);
    if (cfg.decode && cfg.haDisc) mqttClient.subscribe(decoderHaStatusTopic());
    decoderRepublish();
    for (int i = 0; i < 2; i++) {
      _pubOut[i] = true;
      inState[i] = -1;  // force republish of the input states after reconnect
    }
    return true;
  } else {
    Serial.print("failed, rc=");
    Serial.print(mqttClient.state());
    Serial.println(" try again in 5 seconds");
    return false;
  }
}

void setup_ota() {
  Serial.println("Setup OTA");
  // Port defaults to 8266
  // ArduinoOTA.setPort(8266);

  // Hostname defaults to esp8266-[ChipID]
  // ArduinoOTA.setHostname("heatpumpOTA");

  // No authentication by default
  ArduinoOTA.setPassword(cfg.otaPass);

  // Password can be set with it's md5 value as well
  // MD5(admin) = 21232f297a57a5a743894a0e4a801fc3
  // ArduinoOTA.setPasswordHash("21232f297a57a5a743894a0e4a801fc3");

  ArduinoOTA.onStart([]() {
    String type;
    if (ArduinoOTA.getCommand() == U_FLASH) {
      type = "sketch";
    } else { // U_FS
      type = "filesystem";
    }

    // NOTE: if updating FS this would be the place to unmount FS using FS.end()
    Serial.println("Start updating " + type);
  });
  ArduinoOTA.onEnd([]() {
    Serial.println("\nEnd");
  });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    Serial.printf("Progress: %u%%\r", (progress / (total / 100)));
  });
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("Error[%u]: ", error);
    if (error == OTA_AUTH_ERROR) {
      Serial.println("Auth Failed");
    } else if (error == OTA_BEGIN_ERROR) {
      Serial.println("Begin Failed");
    } else if (error == OTA_CONNECT_ERROR) {
      Serial.println("Connect Failed");
    } else if (error == OTA_RECEIVE_ERROR) {
      Serial.println("Receive Failed");
    } else if (error == OTA_END_ERROR) {
      Serial.println("End Failed");
    }
  });
  ArduinoOTA.begin(false);
  Serial.println("OTA MDNS Hostname " + ArduinoOTA.getHostname());
}

// Factory reset without the web password: press the RST button of the board
// FACTORY_RESET_PRESSES times in a row, each time within FACTORY_RESET_WINDOW_MS
// after the previous boot. The press counter lives in RTC memory (survives RST,
// not a power cycle). Software restarts (OTA, web reboot) do not count.
static const uint8_t FACTORY_RESET_PRESSES = 5;
static const unsigned long FACTORY_RESET_WINDOW_MS = 8000;
static const uint32_t RST_MAGIC = 0x4C4D5251;   // "LMRQ"
static bool rstCounterArmed = false;

static void rstCounterWrite(uint32_t count) {
  uint32_t d[2] = { RST_MAGIC, count };
  ESP.rtcUserMemoryWrite(0, d, sizeof(d));
}

static bool factoryResetRequested() {
  rst_info* ri = ESP.getResetInfoPtr();
  if (!ri || ri->reason != 6 /* REASON_EXT_SYS_RST */) {
    rstCounterWrite(0);
    return false;
  }
  uint32_t d[2] = { 0, 0 };
  ESP.rtcUserMemoryRead(0, d, sizeof(d));
  uint32_t count = (d[0] == RST_MAGIC) ? d[1] + 1 : 1;
  if (count >= FACTORY_RESET_PRESSES) {
    rstCounterWrite(0);
    return true;
  }
  rstCounterWrite(count);
  rstCounterArmed = true;
  return false;
}

void setup() {
  digitalWrite(PIN_OUT[0], HIGH);   // keep out1 (D4) released from the very start
  pinMode(PIN_OUT[0], OUTPUT);

  Serial.begin(115200);
  Serial.println("\nlogamatic-mqtt " FW_VERSION " " FW_GIT);
  if (factoryResetRequested()) {
    Serial.println("Factory reset (RST pressed repeatedly)");
    configReset();
  }
  if (!configLoad()) {
    Serial.println("No stored configuration, using defaults");
  }
  build_topics();
  setup_gpio();
  LogamaticCAN.setup();
  bool wifiOk = setup_wifi(wifi_connect_timeout);
  // No/unreachable WiFi: open the setup AP, the web interface stays reachable.
  webconfigBegin(!wifiOk);
  setup_decoder();
  mqttClient.setServer(cfg.mqttServer, cfg.mqttPort);
  mqttClient.setCallback(callback);
  setup_ota();
}

static unsigned long loopentry;
static void pingStats() {
  static unsigned long lastMsg = 0;
  const int MSG_BUFFER_SIZE = 128;
  static char msg[MSG_BUFFER_SIZE];
  static unsigned ping_counter = 0;    
  static unsigned long last = 0;
  static unsigned long max = 0;
  static unsigned count = 0; 
  static unsigned maxrun = 0;
  count++;
  unsigned long now = millis();
  if (now - last > max) {
    max = now - last;
    last = now;
  }

  if (now - loopentry > maxrun) {
    maxrun = now - loopentry;
  }
  unsigned long interval = now - lastMsg;
  if (interval > ping_interval) {
    int rate = count * 1000 / interval;
    ++ping_counter;
    snprintf (msg, MSG_BUFFER_SIZE, "RSSI %d, BSSID %s interval_loop max %lu avg %d/s runt_loop max %u #%u", WiFi.RSSI(), WiFi.BSSIDstr().c_str(), max, rate, maxrun, ping_counter);
    Serial.println(msg);
    mqttPublish(topic_ping, msg);
    lastMsg = now;
    count = 0;
    max = 0;
    maxrun = 0;
  }
}


void loop() {
  loopentry = millis();
  if (rstCounterArmed && millis() > FACTORY_RESET_WINDOW_MS) {
    rstCounterArmed = false;
    rstCounterWrite(0);   // ran long enough: not a reset sequence
  }
  if (wifiLost) {
    // Never reuse a TCP session across a WiFi drop
    wifiLost = false;
    mqttSocket.stop();
    if (mdnsUp) {      // re-announce with the new lease after reconnect
      MDNS.close();
      mdnsUp = false;
    }
  }
  mdns_loop();
  ArduinoOTA.handle();
  yield();
  webconfigLoop();
  yield();

  bool mqtt_connected = try_mqtt_reconnect();
  if (mqtt_connected) {
    mqttClient.loop();

    yield();
    for (int i = 0; i < 2; i++) {
      if (_pubOut[i]) {
        _pubOut[i] = false;
        if (cfg.gpioOut[i]) mqttPublish(topic_out_state[i], outState[i] ? "1" : "0", true);
      }
      if (cfg.gpioIn[i]) {
        int on = !digitalRead(PIN_IN[i]);
        if (on != inState[i]) {
          inState[i] = on;
          mqttPublish(topic_in[i], on ? "1" : "0", true);
        }
      }
    }

    yield();

    LogamaticCAN.loop();
  }
  pingStats();
}
