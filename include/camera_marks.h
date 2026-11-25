#pragma once
#include <stdint.h>
#include <string.h>

struct CameraMark {
  uint32_t ip=0,seen=0;
  uint8_t bssid[6]={};
  bool retrieved=false;
  uint8_t sources=0;
};
constexpr int CAMERA_MARK_LIMIT=12;
constexpr uint32_t CAMERA_MARK_LIFETIME=600000;
class CameraMarks {
public:
  int size() const {return count;}
  const CameraMark &operator[](int i) const {return records[i];}
  void clear() {count=0;}
  const CameraMark *find(const uint8_t *bssid,uint32_t ip,uint32_t now) const {
    int i=index(bssid,ip);
    return i>=0 && now-records[i].seen<CAMERA_MARK_LIFETIME?&records[i]:nullptr;
  }
  void observe(const uint8_t *bssid,uint32_t ip,uint32_t now,uint8_t source=0) {
    use(bssid,ip,now).sources|=source;
  }
  void checked(const uint8_t *bssid,uint32_t ip,uint32_t now,bool retrieved) {
    if(retrieved || find(bssid,ip,now)) use(bssid,ip,now).retrieved=retrieved;
  }
private:
  CameraMark records[CAMERA_MARK_LIMIT];
  uint8_t count=0;
  int index(const uint8_t *bssid,uint32_t ip) const {
    for(int i=0;i<count;++i) if(ip==records[i].ip && !memcmp(bssid,records[i].bssid,6)) return i;
    return -1;
  }
  CameraMark &use(const uint8_t *bssid,uint32_t ip,uint32_t now) {
    int i=index(bssid,ip);
    if(i>=0 && now-records[i].seen>=CAMERA_MARK_LIFETIME) {
      records[i].retrieved=false;records[i].sources=0;
    }
    if(i<0) {
      if(count<CAMERA_MARK_LIMIT) i=count++;
      else {
        i=0;
        for(int j=1;j<count;++j) if(now-records[j].seen>now-records[i].seen) i=j;
      }
      records[i]={};records[i].ip=ip;memcpy(records[i].bssid,bssid,6);
    }
    records[i].seen=now;
    return records[i];
  }
};
