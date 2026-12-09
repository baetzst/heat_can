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
static char topic_status_lockout[TOPIC_BUF_SIZE];
static char topic_cmd_lockout[TOPIC_BUF_SIZE];
static char topic_burner_on[TOPIC_BUF_SIZE];
static char topic_version[TOPIC_BUF_SIZE];

static WiFiClient mqttSocket;
PubSubClient mqttClient(mqttSocket);

volatile bool lockout = false; // burner lockout
volatile bool _pub_lockout = false;
int _burner_on = -1;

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

const uint8_t pin_lockout = D4;
const uint8_t pin_burning = D2;

static void build_topics() {
  buildTopic(topic_status_conn, sizeof(topic_status_conn), "status/connection");
  buildTopic(topic_sub, sizeof(topic_sub), "cmd/#");
  buildTopic(topic_ping, sizeof(topic_ping), "ping");
  buildTopic(topic_status_lockout, sizeof(topic_status_lockout), "status/lockout");
  buildTopic(topic_cmd_lockout, sizeof(topic_cmd_lockout), "cmd/lockout");
  buildTopic(topic_burner_on, sizeof(topic_burner_on), "status/burnerOn");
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
  d.burnerTopic = topic_burner_on;
  d.lockStateTopic = topic_status_lockout;
  d.lockCmdTopic = topic_cmd_lockout;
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

void publish_lockout() {
  mqttPublish(topic_status_lockout, lockout ? "1" : "0", true);
}

void callback(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, topic_cmd_lockout) == 0 && length > 0) {
    if ((char)payload[0] == '1') {
      digitalWrite(pin_lockout, LOW);
      lockout = true;
    } else {
      digitalWrite(pin_lockout, HIGH);
      lockout = false;
    }
    _pub_lockout =  true; 
    return;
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
    _pub_lockout = true;
    _burner_on = -1;  // force republish of burner state after reconnect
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
  pinMode(pin_lockout, OUTPUT);
  digitalWrite(pin_lockout, HIGH); 
  lockout = false;
  pinMode(pin_burning, INPUT_PULLUP);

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
    if (_pub_lockout) {
      publish_lockout();
      _pub_lockout = false;
    }

    yield();

    int burner_on = !digitalRead(pin_burning);
    if (burner_on != _burner_on) {
      _burner_on = burner_on;
      mqttPublish(topic_burner_on, burner_on ? "1" : "0", true);
    }

    yield();

    LogamaticCAN.loop();
  }
  pingStats();
}
