#include "reverse_dns.h"
#include <stdio.h>
#include <string.h>

namespace reverseDNS {
namespace {
constexpr size_t HEADER=12,NAME_MAX_LENGTH=253;
constexpr uint16_t PTR=12,IN=1;

uint16_t word(const uint8_t *data) {return uint16_t(data[0])<<8|data[1];}
void reverseName(uint32_t ip,char (&name)[30]) {
  snprintf(name,sizeof(name),"%u.%u.%u.%u.in-addr.arpa",
    unsigned(ip&255),unsigned(ip>>8&255),unsigned(ip>>16&255),unsigned(ip>>24));
}
bool equalName(const char *a,const char *b) {
  while(*a && *b) {
    char c=*a++,d=*b++;
    if(c>='A' && c<='Z') c+='a'-'A';
    if(d>='A' && d<='Z') d+='a'-'A';
    if(c!=d) return false;
  }
  return *a==*b;
}
bool readName(const uint8_t *data,size_t size,size_t &offset,char *name,size_t capacity) {
  size_t pos=offset,out=0,pointerLimit=pos;
  bool jumped=false;
  while(pos<size) {
    size_t labelAt=pos;
    uint8_t n=data[pos++];
    if((n&0xC0)==0xC0) {
      if(pos==size) return false;
      size_t ref=(size_t(n&0x3F)<<8)|data[pos++];
      if(ref<HEADER || ref>=labelAt || (jumped && ref>=pointerLimit)) return false;
      if(!jumped) offset=pos;
      jumped=true;
      pointerLimit=ref;
      pos=ref;
    } else {
      if(!n) {
        if(!jumped) offset=pos;
        name[out<capacity?out:capacity-1]=0;
        return true;
      }
      if(n>63 || n>size-pos || out+n+(out!=0)>NAME_MAX_LENGTH) return false;
      if(out) {
        if(out<capacity-1) name[out]='.';
        ++out;
      }
      while(n--) {
        uint8_t c=data[pos++];
        if(out<capacity-1) name[out]=c>=32 && c<=126 && c!='.'?c:'?';
        ++out;
      }
    }
  }
  return false;
}
}

size_t ptrQuery(uint8_t (&packet)[QUERY_SIZE],const char *name,uint16_t id,bool multicast) {
  memset(packet,0,sizeof(packet));
  packet[0]=id>>8;packet[1]=id;packet[2]=multicast?0:1;packet[5]=1;
  size_t pos=HEADER;
  for(const char *label=name;*label;) {
    size_t length=strcspn(label,".");
    if(!length || length>63 || pos+length+6>sizeof(packet)) return 0;
    packet[pos++]=length;
    memcpy(packet+pos,label,length);
    pos+=length;label+=length;
    if(*label=='.') ++label;
  }
  packet[pos++]=0;packet[pos++]=0;packet[pos++]=PTR;
  packet[pos++]=0;packet[pos++]=IN;
  return pos;
}

size_t query(uint8_t (&packet)[QUERY_SIZE],uint32_t ip,uint16_t id,bool multicast) {
  char name[30];reverseName(ip,name);
  return ptrQuery(packet,name,id,multicast);
}

Answer ptrAnswer(const uint8_t *data,size_t size,const char *expected,uint16_t id,char *hostname,size_t capacity) {
  if(size<HEADER || capacity==0 || word(data)!=id || (word(data+2)&0xF800)!=0x8000 || word(data+4)!=1) return UNRELATED;
  char owner[NAME_MAX_LENGTH+1];
  size_t pos=HEADER;
  if(!readName(data,size,pos,owner,sizeof(owner)) || !equalName(owner,expected) ||
    size-pos<4 || word(data+pos)!=PTR || word(data+pos+2)!=IN) return UNRELATED;
  pos+=4;
  if(word(data+2)&0x020F) return NO_NAME; // Truncated or negative.

  uint16_t answers=word(data+6);
  while(answers--) {
    if(!readName(data,size,pos,owner,sizeof(owner)) || size-pos<10) return UNRELATED;
    uint16_t type=word(data+pos),recordClass=word(data+pos+2),length=word(data+pos+8);
    pos+=10;
    if(length>size-pos) return UNRELATED;
    size_t end=pos+length;
    if(type==PTR && recordClass==IN && equalName(owner,expected)) {
      if(!readName(data,size,pos,hostname,capacity) || pos!=end) return UNRELATED;
      if(hostname[0]) return HOSTNAME;
    }
    pos=end;
  }
  return NO_NAME;
}

Answer answer(const uint8_t *data,size_t size,uint32_t ip,uint16_t id,char *hostname,size_t capacity) {
  char expected[30];reverseName(ip,expected);
  return ptrAnswer(data,size,expected,id,hostname,capacity);
}
}
