#pragma once
#include "common.h"

class logamaticCan {

    unsigned long _lastrecv;

    void handleRecv();
    void handleSend(byte* payload, unsigned int length);
public:
    void setup();   //< Uses cfg.canBitrateIdx and cfg.topicPrefix
    void loop();
    void mqttRecv(char* topic, byte* payload, unsigned int length);
    char send_topic[TOPIC_BUF_SIZE] = "";
    char recv_topic[TOPIC_BUF_SIZE] = "";
    char regs_topic[TOPIC_BUF_SIZE] = "";

    int _rec = -1;   //< Receive error counter
    int _tec = -1;   //< Transmit error counter
    int _eflg = -1;  //< Error flags
    unsigned int _recv_overflows = 0;

    void checkErrors();

};

extern logamaticCan LogamaticCAN;
