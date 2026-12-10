#include "sd_records.h"
#include <stdio.h>
#include <string.h>

namespace {
constexpr char HEX[]="0123456789ABCDEF";
int hex(char c) {
  if(c>='0' && c<='9') return c-'0';
  if(c>='A' && c<='F') return c-'A'+10;
  if(c>='a' && c<='f') return c-'a'+10;
  return -1;
}
void macText(char (&out)[18],const uint8_t *mac) {
  snprintf(out,sizeof(out),"%02X:%02X:%02X:%02X:%02X:%02X",mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
}
void appendQuoted(char *&out,const char *value) {
  *out++='"';
  for(;*value;++value) {
    if(*value=='"') *out++='"';
    *out++=*value;
  }
  *out++='"';
}
bool validMac(const uint8_t *mac) {
  return !(mac[0]&1) && (mac[0] || mac[1] || mac[2] || mac[3] || mac[4] || mac[5]);
}
bool readBssid(const char *row,uint8_t (&mac)[6]) {
  if(strlen(row)<18 || row[17]!=',') return false;
  for(int i=0;i<6;++i) {
    int hi=hex(row[i*3]),lo=hex(row[i*3+1]);
    if(hi<0 || lo<0 || (i<5 && row[i*3+2]!=':')) return false;
    mac[i]=(hi<<4)|lo;
  }
  return validMac(mac);
}
}

bool parseSavedLogin(const char *row,SavedLogin &login) {
  uint8_t mac[6];
  if(!readBssid(row,mac)) return false;
  const char *value=row+18;
  bool quoted=*value=='"';
  if(quoted) ++value;
  char password[WLAN_PASSKEY_MAX+1]={};
  size_t length=0;
  bool closed=!quoted,valid=true;
  while(*value && *value!='\r' && *value!='\n') {
    char c=*value++;
    if(c=='"') {
      if(!quoted) {valid=false;break;}
      if(*value=='"') ++value;
      else {closed=true;break;}
    } else if(c==',' && !quoted) {valid=false;break;}
    if(length==WLAN_PASSKEY_MAX) {valid=false;break;}
    password[length++]=c;
  }
  if(*value=='\r') ++value;
  if(*value=='\n') ++value;
  valid=valid && closed && !*value && wlanPasskeyValid(password);
  if(valid) {memcpy(login.bssid,mac,sizeof(mac));memcpy(login.passkey,password,sizeof(password));}
  erasePasskey(password,sizeof(password));
  return valid;
}

size_t formatSavedLogin(char *row,size_t capacity,const SavedLogin &login) {
  if(capacity<18+2+2*WLAN_PASSKEY_MAX+2 || !validMac(login.bssid) || !wlanPasskeyValid(login.passkey)) return 0;
  char bssid[18];macText(bssid,login.bssid);
  memcpy(row,bssid,17);row[17]=',';
  char *out=row+18;
  appendQuoted(out,login.passkey);
  *out++='\n';*out=0;
  return out-row;
}

size_t formatWifiRow(char *row,size_t capacity,uint32_t boot,uint64_t uptime,
                     const uint8_t *bssid,const uint8_t *ssid,uint8_t length,uint8_t channel,int8_t rssi) {
  if(length>32 || capacity<195) return 0;
  char bssidText[18];macText(bssidText,bssid);
  int prefix=snprintf(row,capacity,"%08lX,%llu,%s,%u,%d,",static_cast<unsigned long>(boot),
    static_cast<unsigned long long>(uptime),bssidText,unsigned(channel),int(rssi));
  if(prefix<0 || size_t(prefix)+133>=capacity) return 0;
  char label[34]={};size_t first=0,offset=0;
  while(first<length && ssid[first]==' ') ++first;
  if(first<length && (ssid[first]=='=' || ssid[first]=='+' || ssid[first]=='-' || ssid[first]=='@')) label[offset++]='\'';
  for(size_t i=0;i<length;++i)
    label[offset++]=ssid[i]>=32 && ssid[i]<=126?char(ssid[i]):'?';
  char *out=row+prefix;
  appendQuoted(out,label);*out++=',';
  for(size_t i=0;i<length;++i) {*out++=HEX[ssid[i]>>4];*out++=HEX[ssid[i]&15];}
  *out++='\n';*out=0;
  return out-row;
}

uint64_t wifiRecordKey(const uint8_t *bssid,const uint8_t *ssid,uint8_t length) {
  uint64_t hash=14695981039346656037ull;
  for(int i=0;i<6;++i) hash=(hash^bssid[i])*1099511628211ull;
  for(uint8_t i=0;i<length;++i) hash=(hash^ssid[i])*1099511628211ull;
  return hash?hash:1;
}

bool parseSavedCamera(const char *row,SavedCamera &profile) {
  SavedCamera result;
  if(!readBssid(row,result.bssid)) return false;
  const char *separator=strchr(row+18,',');
  if(!separator || separator==row+18 || separator-row-18>16) return false;
  for(const char *p=row+18;p<separator;++p) {
    char c=*p;
    if(!((c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') || c=='-' || c=='_')) return false;
  }
  memcpy(result.label,row+18,separator-row-18);
  const char *url=separator+1;
  if(*url>='0' && *url<='9') {
    const char *split=strchr(url,',');
    if(!split || !parseCameraIp(url,split,result.cameraIp)) return false;
    url=split+1;
  }
  const char *end=url+strcspn(url,"\r\n");
  bool quoted=*url=='"';
  if(quoted) {
    if(end-url<2 || end[-1]!='"') return false;
    ++url;--end;
  }
  if(end-url>int(CAMERA_URL_LIMIT)) return false;
  char address[CAMERA_URL_LIMIT+1]={};
  memcpy(address,url,end-url);
  bool valid=parseCameraUrl(address,result.url);
  erasePasskey(address,sizeof(address));
  if(!result.cameraIp) result.cameraIp=result.url.ip;
  if(valid) profile=result;
  erasePasskey(result.url.path,sizeof(result.url.path));
  return valid;
}

void formatPortLogName(char (&name)[SD_PORT_NAME_SIZE],bool inventory,const char *label,uint32_t ip,
                       uint64_t uptime,uint32_t boot,uint32_t scan,uint8_t collision) {
  char slug[SD_PORT_LABEL_SIZE]={};
  size_t used=0;
  char separator=0;
  for(const char *p=label;p && *p && used<sizeof(slug)-1;++p) {
    const char c=*p;
    const bool alphanumeric=(c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9');
    if(!alphanumeric) {if(used) separator=c=='.'?'.':'-';continue;}
    if(separator && used<sizeof(slug)-2) slug[used++]=separator;
    separator=0;
    slug[used++]=c;
  }
  if(!used && ip) snprintf(slug,sizeof(slug),"%u.%u.%u.%u",unsigned(ip>>24),unsigned(ip>>16&255),
    unsigned(ip>>8&255),unsigned(ip&255));
  else if(!used) snprintf(slug,sizeof(slug),"%llu",static_cast<unsigned long long>(uptime%1000000000000000000ull));
  char extra[5]={};
  if(collision) snprintf(extra,sizeof(extra),"-%u",unsigned(collision));
  snprintf(name,sizeof(name),"%s-%s-%08lX-%08lX%s.csv",inventory?"lan":"ports",slug,
    static_cast<unsigned long>(boot),static_cast<unsigned long>(scan),extra);
}
