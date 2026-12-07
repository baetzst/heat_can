#ifndef COMMON
#define COMMON

#include <Arduino.h>
#include <PubSubClient.h>
#include "config.h"

// Size of buffers holding a full topic ("<prefix><suffix>").
#define TOPIC_BUF_SIZE 112

extern PubSubClient mqttClient;

// Publish helpers: on any incomplete write the TCP connection is dropped,
// because a partially sent packet desyncs the MQTT stream on the broker side.
bool mqttPublishRaw(const char* topic, const uint8_t* data, size_t len, bool retain);
bool mqttPublish(const char* topic, const char* msg, bool retain = false);
// Same as mqttPublish, but prepends the configured topic prefix to `suffix`.
bool mqttPublishSuffix(const char* suffix, const char* msg, bool retain = false);
#endif /* COMMON */
