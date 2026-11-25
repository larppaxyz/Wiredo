#pragma once
#include <Arduino.h>
#include "frame_parser.h"
#include "network.h"

constexpr int CONTACT_LIMIT=96;
enum ListenMode { LISTEN_ALL=0, LISTEN_WIFI=1, LISTEN_BLE=2, LISTEN_NET=3 };
struct Contact {
  uint32_t lastSeen,packets,ip,networkEpoch,lastPing,networkScan;
  float signal, previousSignal;
  uint16_t latency;
  uint8_t mac[6],lanBssid[6];
  uint8_t radio,kind,channel,method;
  int8_t rssi;
  char name[33];
};
struct RadioSnapshot {
  Contact contacts[CONTACT_LIMIT];
  uint32_t wifiPackets=0,blePackets=0,newWifi=0,newBle=0,newNet=0,dropped=0;
  uint32_t rateWifi=0,rateBle=0,generation=0,errors=0;
  uint16_t channelActivity[14]={};
  uint8_t count=0,channel=1,listener=0;
  bool paused=false;
  NetworkState network;
};
bool radioBegin();
void radioSetMode(int mode);
void radioPause(bool pause);
void radioLockChannel(bool lock);
void radioSetChannel(uint8_t channel);
void radioClear();
void radioSnapshot(RadioSnapshot &out);
