#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

enum ContactKind : uint8_t { PEER=0, ACCESS_POINT=1, CLIENT=2, BLE_DEVICE=3, NETWORK_HOST=4 };
struct FrameSource {
  uint8_t mac[6];
  ContactKind kind;
  uint8_t bssid[6],ssid[32],ssidLength;
  bool advertised;
};

// Extract only a transmitter that is actually present in a complete 802.11
// header. Never count destination/BSSID addresses as observed transmitters.
inline bool parseFrameSource(const uint8_t *p,size_t len,FrameSource &out) {
  if(!p || len<2 || (p[0]&3)!=0) return false;
  unsigned type=(p[0]>>2)&3, subtype=p[0]>>4;
  if(type==3) return false;
  if(type==1) {
    // ACK/CTS and control wrappers do not provide a usable transmitter here.
    if(len<16 || !(subtype==8 || subtype==9 || subtype==10 || subtype==11 || subtype==14 || subtype==15)) return false;
  } else if(len<24) return false;
  const uint8_t *ta=p+10;
  uint8_t any=0; for(int i=0;i<6;++i) any|=ta[i];
  if(!any || (ta[0]&1)) return false;
  memcpy(out.mac,ta,6); out.ssidLength=0;out.advertised=false;out.kind=PEER;
  if(type==0) {
    if(subtype==8 || subtype==5) out.kind=ACCESS_POINT;
    else if(subtype==4 || subtype==0 || subtype==2) out.kind=CLIENT;
    // SSID only from beacons/probe responses. Do not retain probe requests,
    // data payloads, authentication contents, or packet captures.
    if((subtype==8 || subtype==5) && len>=36) {
      size_t at=36;
      while(at+2<=len) {
        unsigned tag=p[at], n=p[at+1]; at+=2;
        if(n>len-at) break;
        if(tag==0) {
          if(n<=32) {
            bool hidden=true;
            for(unsigned i=0;i<n;++i) hidden &= p[at+i]==0;
            out.ssidLength=hidden?0:n;
            if(out.ssidLength) memcpy(out.ssid,p+at,out.ssidLength);
            memcpy(out.bssid,p+16,sizeof(out.bssid));
            out.advertised=true;
          }
          break;
        }
        at+=n;
      }
    }
  } else if(type==2) {
    if((p[1]&3)==1) out.kind=CLIENT;
    else if((p[1]&3)==2) out.kind=ACCESS_POINT;
  }
  return true;
}
