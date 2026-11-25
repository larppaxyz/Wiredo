#pragma once
#include <stdint.h>
#include <math.h>
#include <string.h>

// Signal trend only: RSSI cannot establish physical range or direction.
struct SignalTracker {
  static constexpr int CAPACITY=60;
  static constexpr int GAP=-127;
  int16_t samples[CAPACITY];
  int count=0,strongest=-127,weakest=0;
  uint32_t sampleAt=0,rateAt=0,previousPackets=0,observations=0,rate=0,rateCount=0;
  float baseline=0,signal=0;
  bool initialized=false;

  void reset(float initial,uint32_t packets,uint32_t now) {
    count=0;strongest=-127;weakest=0;sampleAt=now;rateAt=now;
    previousPackets=packets;observations=rate=rateCount=0;
    baseline=signal=initial;initialized=true;
    for(int i=0;i<CAPACITY;++i) samples[i]=GAP;
  }
  void zero() {baseline=signal;}
  void update(float smoothed,int rssi,uint32_t packets,uint32_t seen,uint32_t now,bool held=false) {
    if(!initialized) reset(smoothed,packets,now);
    uint32_t delta=packets>=previousPackets?packets-previousPackets:packets;
    previousPackets=packets;
    bool fresh=uint32_t(now-seen)<=2000 && !held;
    if(delta && fresh) {
      signal=smoothed;observations+=delta;rateCount+=delta;
      if(rssi>strongest) strongest=rssi;
      if(rssi<weakest) weakest=rssi;
    }
    if(uint32_t(now-rateAt)>=1000) {
      rate=rateCount*1000/uint32_t(now-rateAt);rateCount=0;rateAt=now;
    }
    uint32_t elapsed=now-sampleAt;
    if(elapsed>=250) {
      uint32_t slots=elapsed/250;
      if(slots>CAPACITY) slots=CAPACITY;
      for(uint32_t i=0;i<slots;++i) {
        if(count==CAPACITY) {memmove(samples,samples+1,(CAPACITY-1)*sizeof(int16_t));count=CAPACITY-1;}
        samples[count++]=(i==slots-1 && fresh)?int16_t(lround(smoothed)):GAP;
      }
      sampleAt=now-elapsed%250;
    }
  }
  bool trendReady() const {
    if(count<8) return false;
    for(int i=count-8;i<count;++i) if(samples[i]==GAP) return false;
    return true;
  }
  // Compare recent one-second windows; ignore graph gaps and sparse histories.
  float trend() const {
    if(!trendReady()) return 0;
    float older=0,recent=0;
    for(int i=count-8;i<count;++i) {
      if(i<count-4) older+=samples[i];else recent+=samples[i];
    }
    return (recent-older)/4.0f;
  }
};
