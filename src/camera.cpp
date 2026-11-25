#include "camera.h"
#include "reverse_dns.h"
#include <Arduino.h>
#include <lwip/sockets.h>
#include <errno.h>
#include <new>
#include <string.h>

namespace {
enum class CommandKind { DISCOVER,FETCH,CANCEL };
struct CameraCommand {
  CommandKind kind=CommandKind::CANCEL;
  uint32_t operation=0,epoch=0;
  CameraUrl url;
  uint32_t cameraIp=0;
};
SemaphoreHandle_t lock;
CameraCommand queued;
uint32_t issued=0;
bool pending=false;
CameraState state;
int socketFd=-1;
uint32_t started=0;
char messageIds[2][43]={},request[320]={},header[1024]={};
size_t requestSize=0,requestSent=0,headerSize=0,expectedSize=0;
bool tcpConnecting=false,headerComplete=false,resendDiscovery=false;
uint16_t mdnsId=0;
uint8_t discoveryStarted=0;
CameraImage *body=nullptr,*image=nullptr;
uint32_t imageOperation=0;

sockaddr_in endpoint(uint32_t ip,uint16_t port) {
  sockaddr_in address{};
  address.sin_family=AF_INET;
  address.sin_port=lwip_htons(port);
  address.sin_addr.s_addr=lwip_htonl(ip);
  return address;
}
bool openSocket(uint32_t own,int type,int protocol) {
  socketFd=lwip_socket(AF_INET,type,protocol);
  if(socketFd<0) return false;
  sockaddr_in source=endpoint(own,0);
  return lwip_fcntl(socketFd,F_SETFL,O_NONBLOCK)==0 &&
    lwip_bind(socketFd,reinterpret_cast<sockaddr *>(&source),sizeof(source))==0;
}
void closeSocket() {
  if(socketFd>=0) lwip_close(socketFd);
  socketFd=-1;
}
void releaseWork() {
  closeSocket();
  if(body) body->release();
  body=nullptr;
  requestSize=requestSent=headerSize=expectedSize=0;
  headerComplete=tcpConnecting=false;
  request[0]=0;
}
void clearImage() {
  xSemaphoreTake(lock,portMAX_DELAY);
  if(image) image->release();
  image=nullptr;imageOperation=0;
  xSemaphoreGive(lock);
}
void fail(CameraError error) {
  releaseWork();
  state.phase=CAM_ERROR;state.error=error;
}
void makeMessageId(char (&messageId)[43]) {
  uint32_t a=esp_random(),b=esp_random(),c=esp_random(),d=esp_random();
  snprintf(messageId,sizeof(messageId),"uuid:%08lx-%04lx-%04lx-%04lx-%04lx%08lx",
    static_cast<unsigned long>(a),static_cast<unsigned long>(b>>16),static_cast<unsigned long>((b&0xfff)|0x4000),
    static_cast<unsigned long>((c>>16&0x3fff)|0x8000),static_cast<unsigned long>(c&0xffff),static_cast<unsigned long>(d));
}
bool discoverySend(uint32_t address,uint16_t port,const void *packet,size_t length,uint8_t ttl) {
  if(lwip_setsockopt(socketFd,IPPROTO_IP,IP_MULTICAST_TTL,&ttl,sizeof(ttl))!=0) return false;
  sockaddr_in target=endpoint(address,port);
  return lwip_sendto(socketFd,packet,length,0,reinterpret_cast<sockaddr *>(&target),sizeof(target))==int(length);
}
bool sendOnvif(bool generic) {
  char packet[896];
  int length=snprintf(packet,sizeof(packet),
    "<s:Envelope xmlns:s=\"http://www.w3.org/2003/05/soap-envelope\" "
    "xmlns:a=\"http://schemas.xmlsoap.org/ws/2004/08/addressing\" xmlns:d=\"http://schemas.xmlsoap.org/ws/2005/04/discovery\" "
    "xmlns:dn=\"http://www.onvif.org/ver10/network/wsdl\" xmlns:tds=\"http://www.onvif.org/ver10/device/wsdl\"><s:Header>"
    "<a:MessageID>%s</a:MessageID><a:To>urn:schemas-xmlsoap-org:ws:2005:04:discovery</a:To>"
    "<a:Action>http://schemas.xmlsoap.org/ws/2005/04/discovery/Probe</a:Action></s:Header>"
    "<s:Body><d:Probe><d:Types>%s</d:Types></d:Probe></s:Body></s:Envelope>",
    messageIds[generic?1:0],generic?"tds:Device":"dn:NetworkVideoTransmitter");
  if(length<=0 || size_t(length)>=sizeof(packet)) return false;
  return discoverySend(0xEFFFFFFA,3702,packet,length,1);
}
void sendDiscovery() {
  bool typed=sendOnvif(false),generic=sendOnvif(true);
  if(typed || generic) discoveryStarted|=CAM_ONVIF;
  char ssdp[196];
  int size=snprintf(ssdp,sizeof(ssdp),"M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
    "MAN: \"ssdp:discover\"\r\nMX: 2\r\nST: %s\r\n\r\n",SSDP_CAMERA_TYPE);
  if(size>0 && size_t(size)<sizeof(ssdp) && discoverySend(0xEFFFFFFA,1900,ssdp,size,1)) discoveryStarted|=CAM_SSDP;
  uint8_t mdns[reverseDNS::QUERY_SIZE];
  size_t length=reverseDNS::ptrQuery(mdns,RTSP_SERVICE,mdnsId,true);
  if(length && discoverySend(reverseDNS::MDNS_ADDRESS,reverseDNS::MDNS_PORT,mdns,length,255)) discoveryStarted|=CAM_RTSP;
}
bool startDiscovery(uint32_t own) {
  if(!openSocket(own,SOCK_DGRAM,IPPROTO_UDP)) return false;
  sockaddr_in source=endpoint(own,0);
  if(lwip_setsockopt(socketFd,IPPROTO_IP,IP_MULTICAST_IF,&source.sin_addr,sizeof(source.sin_addr))!=0) return false;
  makeMessageId(messageIds[0]);makeMessageId(messageIds[1]);
  mdnsId=uint16_t(esp_random());discoveryStarted=0;resendDiscovery=false;
  sendDiscovery();
  return discoveryStarted!=0;
}
void noteCamera(uint32_t ip,uint8_t source) {
  for(int i=0;i<state.count;++i) if(state.addresses[i]==ip) {state.sources[i]|=source;return;}
  if(state.count==CAMERA_LIMIT) return;
  state.addresses[state.count]=ip;
  state.sources[state.count++]=source;
}
void readProbeMatches(uint32_t own,uint32_t mask) {
  char packet[3000];
  for(int i=0;i<4;++i) {
    sockaddr_in source{};socklen_t length=sizeof(source);
    int received=lwip_recvfrom(socketFd,packet,sizeof(packet),MSG_DONTWAIT,reinterpret_cast<sockaddr *>(&source),&length);
    if(received<=0) return;
    uint32_t ip=lwip_ntohl(source.sin_addr.s_addr);
    if(received==sizeof(packet) || !cameraPeer(ip,own,mask)) continue;
    if((discoveryStarted&CAM_RTSP) && lwip_ntohs(source.sin_port)==reverseDNS::MDNS_PORT) {
      char service[64];
      if(reverseDNS::ptrAnswer(reinterpret_cast<const uint8_t *>(packet),received,RTSP_SERVICE,mdnsId,service,sizeof(service))==reverseDNS::HOSTNAME)
        noteCamera(ip,CAM_RTSP);
    } else if((discoveryStarted&CAM_ONVIF) && (onvifProbeMatch(packet,received,messageIds[0]) ||
      onvifProbeMatch(packet,received,messageIds[1]))) noteCamera(ip,CAM_ONVIF);
    else if((discoveryStarted&CAM_SSDP) && ssdpCameraMatch(packet,received)) noteCamera(ip,CAM_SSDP);
  }
}
bool connectSnapshot(uint32_t own,const CameraUrl &url) {
  if(!openSocket(own,SOCK_STREAM,IPPROTO_TCP)) return false;
  int length=snprintf(request,sizeof(request),
    "GET %s HTTP/1.0\r\nHost: %u.%u.%u.%u:%u\r\nAccept: image/jpeg\r\nConnection: close\r\n\r\n",
    url.path,unsigned(url.ip>>24),unsigned(url.ip>>16&255),unsigned(url.ip>>8&255),unsigned(url.ip&255),unsigned(url.port));
  if(length<=0 || size_t(length)>=sizeof(request)) return false;
  requestSize=length;
  sockaddr_in target=endpoint(url.ip,url.port);
  if(lwip_connect(socketFd,reinterpret_cast<sockaddr *>(&target),sizeof(target))==0) return true;
  tcpConnecting=errno==EINPROGRESS || errno==EWOULDBLOCK;
  return tcpConnecting;
}
void completeImage() {
  uint8_t first[2],last[2];
  if(body->size()<4 || body->read(0,first,2)!=2 || body->read(body->size()-2,last,2)!=2 ||
     first[0]!=0xFF || first[1]!=0xD8 || last[0]!=0xFF || last[1]!=0xD9) {
    fail(CAM_FORMAT);return;
  }
  xSemaphoreTake(lock,portMAX_DELAY);
  image=body;body=nullptr;imageOperation=state.operation;
  xSemaphoreGive(lock);
  releaseWork();
  state.phase=CAM_IMAGE;
}
void readSnapshot() {
  if(tcpConnecting) {
    fd_set writable;FD_ZERO(&writable);FD_SET(socketFd,&writable);
    timeval timeout{};
    int ready=lwip_select(socketFd+1,nullptr,&writable,nullptr,&timeout);
    if(ready<0) {fail(CAM_TRANSPORT);return;}
    if(!ready) return;
    int error;socklen_t size=sizeof(error);
    if(lwip_getsockopt(socketFd,SOL_SOCKET,SO_ERROR,&error,&size)!=0 || error) {fail(CAM_TRANSPORT);return;}
    tcpConnecting=false;
  }
  if(requestSent<requestSize) {
    int sent=lwip_send(socketFd,request+requestSent,requestSize-requestSent,MSG_DONTWAIT);
    if(sent<0 && errno!=EWOULDBLOCK && errno!=EAGAIN) fail(CAM_TRANSPORT);
    if(sent>0) requestSent+=sent;
    return;
  }
  uint8_t packet[1024];
  int received=lwip_recv(socketFd,packet,sizeof(packet),MSG_DONTWAIT);
  if(received<0) {
    if(errno!=EWOULDBLOCK && errno!=EAGAIN) fail(CAM_TRANSPORT);
    return;
  }
  if(!received) {
    if(headerComplete && !expectedSize) completeImage();
    else fail(CAM_FORMAT);
    return;
  }
  int offset=0;
  while(!headerComplete && offset<received) {
    if(headerSize==sizeof(header)) {fail(CAM_FORMAT);return;}
    header[headerSize++]=packet[offset++];
    if(headerSize<4 || memcmp(header+headerSize-4,"\r\n\r\n",4)) continue;
    CameraHeader result=parseCameraHeader(header,headerSize,state.httpStatus,expectedSize);
    if(result!=CAMERA_HEADER_OK) {
      fail(result==CAMERA_HEADER_HTTP?CAM_HTTP:result==CAMERA_HEADER_SIZE?CAM_SIZE:CAM_FORMAT);return;
    }
    body=new(std::nothrow) CameraImage;
    if(!body) {fail(CAM_MEMORY);return;}
    headerComplete=true;
  }
  if(!headerComplete) return;
  size_t size=received-offset,limit=expectedSize?expectedSize:CAMERA_JPEG_LIMIT;
  if(size>limit-body->size()) {fail(CAM_SIZE);return;}
  if(!body->append(packet+offset,size)) {fail(CAM_MEMORY);return;}
  if(expectedSize && body->size()==expectedSize) completeImage();
}
uint32_t post(CommandKind kind,uint32_t epoch,const CameraUrl *url=nullptr,uint32_t cameraIp=0) {
  xSemaphoreTake(lock,portMAX_DELAY);
  queued={};queued.kind=kind;queued.epoch=epoch;queued.operation=++issued;
  if(url) queued.url=*url;
  queued.cameraIp=cameraIp;
  uint32_t operation=queued.operation;
  pending=true;
  xSemaphoreGive(lock);
  return operation;
}
}

bool cameraBegin() {lock=xSemaphoreCreateMutex();return lock!=nullptr;}
void cameraReset() {
  releaseWork();clearImage();state={};
  xSemaphoreTake(lock,portMAX_DELAY);
  queued={};pending=false;
  xSemaphoreGive(lock);
}
void cameraTick(uint32_t now,uint32_t epoch,uint32_t own,uint32_t mask) {
  CameraCommand command;
  xSemaphoreTake(lock,portMAX_DELAY);
  if(pending) {command=queued;queued={};pending=false;}
  xSemaphoreGive(lock);
  if(command.epoch==epoch && command.operation) {
    releaseWork();clearImage();state.operation=command.operation;state.httpStatus=0;state.error=CAM_OK;started=now;
    switch(command.kind) {
      case CommandKind::DISCOVER:
        state.targetIp=0;
        state.count=0;state.phase=CAM_DISCOVERING;
        if(!startDiscovery(own)) fail(CAM_TRANSPORT);
        break;
      case CommandKind::FETCH:
        state.targetIp=command.cameraIp?command.cameraIp:command.url.ip;
        state.phase=CAM_FETCHING;
        if(!cameraPeer(command.url.ip,own,mask) || !cameraPeer(state.targetIp,own,mask)) fail(CAM_ADDRESS);
        else if(!connectSnapshot(own,command.url)) fail(CAM_TRANSPORT);
        break;
      case CommandKind::CANCEL:state.phase=CAM_IDLE;break;
    }
  }
  if(state.phase==CAM_DISCOVERING) {
    if(!resendDiscovery && now-started>=750) {sendDiscovery();resendDiscovery=true;}
    readProbeMatches(own,mask);
    if(now-started>=3200) {closeSocket();state.phase=CAM_DISCOVERED;}
  } else if(state.phase==CAM_FETCHING) {
    if(now-started>=8000) fail(CAM_TIMEOUT);
    else readSnapshot();
  }
}
const CameraState &cameraState() {return state;}
uint32_t cameraDiscover(uint32_t epoch) {return post(CommandKind::DISCOVER,epoch);}
void cameraNoteCandidate(uint32_t ip,uint8_t source) {noteCamera(ip,source);}
uint32_t cameraFetch(uint32_t epoch,const CameraUrl &url,uint32_t cameraIp) {return post(CommandKind::FETCH,epoch,&url,cameraIp);}
void cameraCancel(uint32_t epoch) {post(CommandKind::CANCEL,epoch);}
CameraImage *cameraTakeImage(uint32_t operation) {
  xSemaphoreTake(lock,portMAX_DELAY);
  CameraImage *result=nullptr;
  if(imageOperation==operation && image) {
    result=image;
    image=nullptr;imageOperation=0;
  }
  xSemaphoreGive(lock);
  return result;
}
CameraImage *cameraShareImage(uint32_t operation) {
  xSemaphoreTake(lock,portMAX_DELAY);
  CameraImage *result=imageOperation==operation?image:nullptr;
  if(result) result->retain();
  xSemaphoreGive(lock);
  return result;
}
