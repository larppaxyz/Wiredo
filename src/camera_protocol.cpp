#include "camera_protocol.h"
#include <string.h>

namespace {
bool digit(char c) {return c>='0' && c<='9';}
bool hex(char c) {return digit(c) || (c>='a' && c<='f') || (c>='A' && c<='F');}
bool whitespace(char c) {return c==' ' || c=='\t' || c=='\r' || c=='\n';}
char lower(char c) {return c>='A' && c<='Z'?c+('a'-'A'):c;}

bool decimal(const char *&p,const char *end,unsigned &value,unsigned maximum) {
  if(p==end || !digit(*p)) return false;
  value=0;
  while(p!=end && digit(*p)) {
    value=value*10+(*p++-'0');
    if(value>maximum) return false;
  }
  return true;
}
bool readAddress(const char *&p,const char *end,uint32_t &ip) {
  uint32_t address=0;
  for(int i=0;i<4;++i) {
    const char *start=p;unsigned octet;
    if(!decimal(p,end,octet,255) || p-start>3 || (p-start>1 && *start=='0')) return false;
    address=(address<<8)|octet;
    if(i<3 && (p==end || *p++!='.')) return false;
  }
  ip=address;
  return true;
}
bool equal(const char *first,const char *last,const char *value,bool ignoreCase=false) {
  for(;first!=last && *value;++first,++value)
    if((ignoreCase?lower(*first):*first)!=(ignoreCase?lower(*value):*value)) return false;
  return first==last && *value==0;
}
bool element(const char *xml,const char *end,const char *name,const char *&first,const char *&last) {
  while(xml<end) {
    const char *tag=static_cast<const char *>(memchr(xml,'<',end-xml));
    if(!tag || end-tag<2) return false;
    const char *local=tag+1,*p=local;
    while(p<end && !whitespace(*p) && *p!='>' && *p!='/') {
      if(*p==':') local=p+1;
      ++p;
    }
    const char *close=static_cast<const char *>(memchr(p,'>',end-p));
    if(!close) return false;
    xml=close+1;
    if(!equal(local,p,name) || close[-1]=='/') continue;
    first=xml;
    last=static_cast<const char *>(memchr(first,'<',end-first));
    if(!last || end-last<3 || last[1]!='/') return false;
    p=local=last+2;
    while(p<end && !whitespace(*p) && *p!='>') {
      if(*p==':') local=p+1;
      ++p;
    }
    if(!equal(local,p,name)) return false;
    while(first<last && whitespace(*first)) ++first;
    while(last>first && whitespace(last[-1])) --last;
    return true;
  }
  return false;
}
bool containsToken(const char *first,const char *last,const char *name,bool qname=false) {
  while(first<last) {
    const char *local=first;
    while(first<last && !whitespace(*first)) {
      if(qname && *first==':') local=first+1;
      ++first;
    }
    if(equal(local,first,name)) return true;
    while(first<last && whitespace(*first)) ++first;
  }
  return false;
}
}

bool parseCameraUrl(const char *url,CameraUrl &parsed) {
  size_t length=strnlen(url,CAMERA_URL_LIMIT+1);
  if(length>CAMERA_URL_LIMIT || length<8 || strncmp(url,"http://",7)) return false;
  const char *p=url+7,*end=url+length;
  CameraUrl result;
  if(!readAddress(p,end,result.ip)) return false;
  if(p!=end && *p==':') {
    unsigned port;++p;
    if(!decimal(p,end,port,65535) || !port) return false;
    result.port=port;
  }
  if(p==end || *p!='/') return false;
  for(const char *c=p;c<end;++c) {
    if((lower(*c)>='a' && lower(*c)<='z') || digit(*c) || strchr("-._~!$&'()*+,;=:@/?",*c)) continue;
    if(*c!='%' || end-c<3 || !hex(c[1]) || !hex(c[2])) return false;
    c+=2;
  }
  memcpy(result.path,p,end-p);
  parsed=result;
  return true;
}
bool parseCameraIp(const char *first,const char *last,uint32_t &ip) {
  return readAddress(first,last,ip) && first==last && ip!=0;
}
bool c200Hostname(const char *name) {
  return (name[0]=='C' || name[0]=='c') && strncmp(name+1,"200",3)==0;
}

bool cameraPeer(uint32_t ip,uint32_t own,uint32_t mask) {
  uint32_t host=ip&~mask;
  return own && mask && ip!=own && (ip>>24)>0 && (ip>>24)!=127 && (ip>>24)<224 &&
    (ip&mask)==(own&mask) && (mask==0xFFFFFFFE || (host && host!=~mask));
}

bool onvifProbeMatch(const char *xml,size_t size,const char *messageId) {
  const char *end=xml+size,*first,*last;
  if(!element(xml,end,"RelatesTo",first,last) || !equal(first,last,messageId)) return false;
  if(!element(xml,end,"Action",first,last) || !equal(first,last,"http://schemas.xmlsoap.org/ws/2005/04/discovery/ProbeMatches")) return false;
  bool video=element(xml,end,"Types",first,last) && containsToken(first,last,"NetworkVideoTransmitter",true);
  if(!video && element(xml,end,"Scopes",first,last))
    video=containsToken(first,last,"onvif://www.onvif.org/type/video_encoder") ||
      containsToken(first,last,"onvif://www.onvif.org/Profile/Streaming");
  return video && element(xml,end,"XAddrs",first,last) && first!=last;
}

bool ssdpCameraMatch(const char *response,size_t size) {
  if(size<13 || memcmp(response,"HTTP/1.1 200",12) || !whitespace(response[12])) return false;
  bool type=false,location=false;
  const char *end=response+size;
  for(const char *line=response;line<end;) {
    const char *newline=static_cast<const char *>(memchr(line,'\n',end-line));
    if(!newline) return false;
    const char *last=newline;
    while(last>line && whitespace(last[-1])) --last;
    if(last==line) return type && location;
    const char *colon=static_cast<const char *>(memchr(line,':',last-line));
    if(colon) {
      const char *value=colon+1;
      while(value<last && whitespace(*value)) ++value;
      if(equal(line,colon,"st",true)) type=equal(value,last,SSDP_CAMERA_TYPE,true);
      if(equal(line,colon,"location",true)) location=value<last;
    }
    line=newline+1;
  }
  return false;
}

CameraHeader parseCameraHeader(const char *data,size_t size,uint16_t &status,size_t &bodyLength) {
  status=0;bodyLength=0;
  if(size<16 || (memcmp(data,"HTTP/1.0 ",9) && memcmp(data,"HTTP/1.1 ",9))) return CAMERA_HEADER_BAD;
  const char *end=data+size,*p=data+9;
  unsigned code;
  if(!decimal(p,end,code,999) || p!=data+12 || (*p!=' ' && *p!='\r')) return CAMERA_HEADER_BAD;
  status=code;
  if(status!=200) return CAMERA_HEADER_HTTP;
  bool hasLength=false,hasType=false;
  for(const char *line=data;line<end;) {
    const char *newline=static_cast<const char *>(memchr(line,'\n',end-line));
    if(!newline || newline==line || newline[-1]!='\r') return CAMERA_HEADER_BAD;
    const char *last=newline-1;
    if(last==line) return newline+1==end && hasType?CAMERA_HEADER_OK:CAMERA_HEADER_FORMAT;
    const char *colon=static_cast<const char *>(memchr(line,':',last-line));
    if(line!=data && colon) {
      const char *value=colon+1;
      while(value<last && whitespace(*value)) ++value;
      while(last>value && whitespace(last[-1])) --last;
      if(equal(line,colon,"Content-Length",true)) {
        unsigned length;
        if(hasLength || !decimal(value,last,length,CAMERA_JPEG_LIMIT+1) || value!=last || length<4 || length>CAMERA_JPEG_LIMIT)
          return CAMERA_HEADER_SIZE;
        hasLength=true;bodyLength=length;
      } else if(equal(line,colon,"Content-Type",true)) {
        const char *parameters=static_cast<const char *>(memchr(value,';',last-value));
        if(hasType || !equal(value,parameters?parameters:last,"image/jpeg",true)) return CAMERA_HEADER_FORMAT;
        hasType=true;
      } else if(equal(line,colon,"Transfer-Encoding",true) && !equal(value,last,"identity",true)) return CAMERA_HEADER_FORMAT;
    }
    line=newline+1;
  }
  return CAMERA_HEADER_BAD;
}
