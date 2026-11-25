#include "host_names.h"
#include "reverse_dns.h"
#include <esp_system.h>
#include <lwip/sockets.h>

namespace {
constexpr int HOST_LIMIT=256;
constexpr uint32_t RETRY_DELAY=120000,QUERY_INTERVAL=125,QUERY_TIMEOUT=1000;
enum Transport : uint8_t { DNS,MDNS,MDNS_NEXT };
struct PendingName {uint32_t ip,sent;uint16_t id;Transport transport;};
struct Recent {uint32_t ip,requested;};
PendingName pending[8]{};
Recent recent[HOST_LIMIT]{};
uint32_t backlog[HOST_LIMIT]{},resolver=0,lastSent=0;
int sock=-1,readIndex=0,length=0,recentPosition=0;
uint16_t sequence=0;
bool multicastReady=false;

sockaddr_in endpoint(uint32_t ip,uint16_t port) {
  sockaddr_in target{};
  target.sin_family=AF_INET;
  target.sin_port=lwip_htons(port);
  target.sin_addr.s_addr=lwip_htonl(ip);
  return target;
}
bool localResolver(uint32_t candidate,uint32_t own,uint32_t mask) {
  if(!candidate || candidate==own || (candidate&mask)!=(own&mask) || candidate>>24>=224) return false;
  return mask==0xFFFFFFFE || ((candidate&~mask)!=0 && (candidate&~mask)!=~mask);
}
void send(PendingName &entry,uint32_t now,Transport transport) {
  bool multicast=transport==MDNS;
  uint8_t packet[reverseDNS::QUERY_SIZE];
  uint16_t id=++sequence;
  size_t size=reverseDNS::query(packet,entry.ip,id,multicast);
  sockaddr_in target=multicast?endpoint(reverseDNS::MDNS_ADDRESS,reverseDNS::MDNS_PORT):endpoint(resolver,reverseDNS::DNS_PORT);
  int count=lwip_sendto(sock,packet,size,MSG_DONTWAIT,reinterpret_cast<sockaddr *>(&target),sizeof(target));
  entry={entry.ip,now,id,transport};
  lastSent=now;
  if(count!=int(size)) {
    if(!multicast && multicastReady) entry.transport=MDNS_NEXT;
    else entry.ip=0;
  }
}
void receive(uint32_t now,uint32_t epoch,HostNameCallback callback) {
  uint8_t data[512];
  for(int i=0;i<8;++i) {
    sockaddr_in source{};socklen_t size=sizeof(source);
    int count=lwip_recvfrom(sock,data,sizeof(data),MSG_DONTWAIT,reinterpret_cast<sockaddr *>(&source),&size);
    if(count<=0) break;
    uint32_t address=lwip_ntohl(source.sin_addr.s_addr);
    uint16_t port=lwip_ntohs(source.sin_port);
    for(auto &entry:pending) {
      if(!entry.ip || now-entry.sent>=QUERY_TIMEOUT || entry.transport==MDNS_NEXT) continue;
      bool multicast=entry.transport==MDNS;
      if(address!=(multicast?entry.ip:resolver) || port!=(multicast?reverseDNS::MDNS_PORT:reverseDNS::DNS_PORT)) continue;
      char name[33]{};
      switch(reverseDNS::answer(data,count,entry.ip,entry.id,name,sizeof(name))) {
        case reverseDNS::HOSTNAME:callback(entry.ip,epoch,name);entry.ip=0;break;
        case reverseDNS::NO_NAME:
          if(!multicast && multicastReady) entry.transport=MDNS_NEXT;
          else entry.ip=0;
          break;
        case reverseDNS::UNRELATED:break;
      }
    }
  }
}
}

void hostNamesBegin(uint32_t ip,uint32_t mask,uint32_t primary,uint32_t secondary) {
  hostNamesEnd();
  resolver=localResolver(primary,ip,mask)?primary:localResolver(secondary,ip,mask)?secondary:0;
  sock=lwip_socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
  if(sock<0) return;
  sockaddr_in local=endpoint(ip,0);
  if(lwip_bind(sock,reinterpret_cast<sockaddr *>(&local),sizeof(local))!=0) {hostNamesEnd();return;}
  uint8_t ttl=255;
  multicastReady=lwip_setsockopt(sock,IPPROTO_IP,IP_MULTICAST_IF,&local.sin_addr,sizeof(local.sin_addr))==0 &&
    lwip_setsockopt(sock,IPPROTO_IP,IP_MULTICAST_TTL,&ttl,sizeof(ttl))==0;
  if(!resolver && !multicastReady) {hostNamesEnd();return;}
  sequence=uint16_t(esp_random());
}

void hostNamesEnd() {
  if(sock>=0) lwip_close(sock);
  sock=-1;resolver=0;multicastReady=false;
  readIndex=length=recentPosition=0;
  for(auto &entry:pending) entry={};
  for(auto &entry:recent) entry={};
}

void hostNamesQueue(uint32_t ip,uint32_t now,bool refresh) {
  if(sock<0 || !ip) return;
  Recent *record=nullptr;
  for(auto &entry:recent) if(entry.ip==ip) {record=&entry;break;}
  if(record && !refresh && now-record->requested<RETRY_DELAY) return;
  for(auto &entry:pending) if(entry.ip==ip) {
    if(!refresh) return;
    entry.ip=0;
  }
  for(int i=0;i<length;++i) if(backlog[(readIndex+i)%HOST_LIMIT]==ip) return;
  if(length==HOST_LIMIT) return;
  backlog[(readIndex+length++)%HOST_LIMIT]=ip;
  if(!record) record=&recent[recentPosition++%HOST_LIMIT];
  *record={ip,now};
}

void hostNamesTick(uint32_t now,uint32_t epoch,HostNameCallback callback) {
  if(sock<0) return;
  receive(now,epoch,callback);
  PendingName *available=nullptr,*fallback=nullptr;
  for(auto &entry:pending) {
    if(entry.ip && now-entry.sent>=QUERY_TIMEOUT) {
      if(entry.transport==DNS && multicastReady) entry.transport=MDNS_NEXT;
      else if(entry.transport!=MDNS_NEXT) entry.ip=0;
    }
    if(entry.ip && entry.transport==MDNS_NEXT && !fallback) fallback=&entry;
    if(!entry.ip && !available) available=&entry;
  }
  if(now-lastSent<QUERY_INTERVAL) return;
  if(fallback) {send(*fallback,now,MDNS);return;}
  if(!length || !available) return;
  available->ip=backlog[readIndex];
  readIndex=(readIndex+1)%HOST_LIMIT;--length;
  bool useDNS=resolver && (available->ip>>16)!=0xA9FE; // IPv4 link-local names are multicast-only.
  if(useDNS || multicastReady) send(*available,now,useDNS?DNS:MDNS);
  else available->ip=0;
}
bool hostNamesPending() {
  if(length) return true;
  for(const auto &entry:pending) if(entry.ip) return true;
  return false;
}
