#pragma once
#include "wlan_passkey.h"
#include "camera_protocol.h"
#include <stddef.h>
#include <stdint.h>

constexpr size_t SD_LOGIN_LIMIT=16;
struct SavedLogin {
  uint8_t bssid[6];
  char passkey[WLAN_PASSKEY_MAX+1];
};
bool parseSavedLogin(const char *row,SavedLogin &login);
size_t formatSavedLogin(char *row,size_t capacity,const SavedLogin &login);
size_t formatWifiRow(char *row,size_t capacity,uint32_t boot,uint64_t uptime,
                     const uint8_t *bssid,const uint8_t *ssid,uint8_t length,uint8_t channel,int8_t rssi);
uint64_t wifiRecordKey(const uint8_t *bssid,const uint8_t *ssid,uint8_t length);
constexpr int SD_CAMERA_LIMIT=8;
struct SavedCamera {
  uint8_t bssid[6]={};
  char label[17]={};
  CameraUrl url;
  uint32_t cameraIp=0;
};
bool parseSavedCamera(const char *row,SavedCamera &profile);

constexpr size_t SD_PORT_NAME_SIZE=51,SD_PORT_LABEL_SIZE=19;
void formatPortLogName(char (&name)[SD_PORT_NAME_SIZE],bool inventory,const char *label,uint32_t ip,
                       uint64_t uptime,uint32_t boot,uint32_t scan,uint8_t collision=0);
