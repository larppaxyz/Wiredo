#pragma once
#include <stdint.h>
#include <stddef.h>

struct LocalRange {
  uint32_t own=0,mask=0,first=0,last=0;
  uint16_t count=0;
  uint8_t prefix=0;
  bool limited=false;
  bool contains(uint32_t ip) const {return count && ip!=own && ip>=first && ip<=last && (ip&mask)==(own&mask);}
};
inline LocalRange localRange(uint32_t own,uint32_t mask) {
  LocalRange r{};r.own=own;r.mask=mask;
  uint32_t inverse=~mask;
  if(!mask || (inverse&(inverse+1)) || !own || (own>>24)>=224 || (own>>24)==127) return r;
  for(uint32_t bit=0x80000000;mask&bit;bit>>=1) {++r.prefix;if(!bit) break;}
  uint32_t net=own&mask,broadcast=net|inverse;
  if(inverse==0) return r;
  if(inverse==1) {r.first=net;r.last=broadcast;r.count=1;return r;}
  r.first=net+1;r.last=broadcast-1;
  if(inverse>255) {r.first=(own&0xFFFFFF00)+1;r.last=(own&0xFFFFFF00)+254;r.limited=true;}
  if(r.first>r.last) return r;
  r.count=uint16_t(r.last-r.first+1)-(own>=r.first && own<=r.last?1:0);
  return r;
}
inline uint16_t internetChecksum(const uint8_t *data,size_t length) {
  uint32_t sum=0;
  for(size_t i=0;i+1<length;i+=2) sum+=(uint16_t(data[i])<<8)|data[i+1];
  if(length&1) sum+=uint16_t(data[length-1])<<8;
  while(sum>>16) sum=(sum&0xFFFF)+(sum>>16);
  return uint16_t(~sum);
}
inline uint32_t networkWord(const uint8_t *p) {return uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3];}
struct EchoReply {uint32_t ip,sent;uint16_t sequence;};
inline bool decodeEchoReply(const uint8_t *packet,size_t length,uint16_t id,uint32_t epoch,uint32_t source,EchoReply &reply) {
  if(!packet || length<20 || packet[0]>>4!=4 || packet[9]!=1) return false;
  size_t header=(packet[0]&15)*4,total=(uint16_t(packet[2])<<8)|packet[3];
  if(header<20 || total<header+20 || total>length || networkWord(packet+12)!=source) return false;
  const uint8_t *icmp=packet+header;
  if(icmp[0]!=0 || icmp[1]!=0 || internetChecksum(icmp,total-header)!=0) return false;
  if(((uint16_t(icmp[4])<<8)|icmp[5])!=id || networkWord(icmp+8)!=0x3044485A || networkWord(icmp+16)!=epoch) return false;
  reply.ip=source;reply.sent=networkWord(icmp+12);reply.sequence=uint16_t(icmp[6])<<8|icmp[7];return true;
}
