#pragma once
#include "sd_records.h"
#include <string.h>

class SavedSchedule {
public:
  static constexpr uint32_t INTERVAL_MS=300000;

  uint32_t elapsed(const uint8_t *bssid,uint32_t now) const {
    int i=find(bssid);
    return i<0?UINT32_MAX:now-entries[i].at;
  }
  void attempted(const uint8_t *bssid,uint32_t now) {
    int i=find(bssid);
    if(i<0) i=next++%SD_LOGIN_LIMIT;
    memcpy(entries[i].bssid,bssid,6);
    entries[i].at=now;
  }
private:
  struct Entry {uint8_t bssid[6];uint32_t at;};
  Entry entries[SD_LOGIN_LIMIT]={};
  size_t next=0;
  int find(const uint8_t *bssid) const {
    for(size_t i=0;i<SD_LOGIN_LIMIT;++i) if(!memcmp(entries[i].bssid,bssid,6)) return i;
    return -1;
  }
};
