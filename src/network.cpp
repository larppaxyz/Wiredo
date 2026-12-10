#include "network.h"
#include "host_names.h"
#include "mac_vendor.h"
#include "saved_schedule.h"
#include "sd_storage.h"
#include "subnet.h"
#include "wlan_passkey.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_netif.h>
#include <lwip/sockets.h>
#include <lwip/etharp.h>
#include <lwip/tcpip.h>
#include <lwip/netif.h>
#include <atomic>
#include <new>
#include <algorithm>

namespace {
NetworkState status;
HostCallback foundHost;
HostScanCallback completedHostScan;
HostNameCallback foundName;
PortScanTargetCallback discoveredPortTarget;
std::atomic<bool> enabled{true},rescan{false};
std::atomic<bool> scanPaused{false},commandPending{false};
struct PingTarget {uint32_t ip,epoch;bool immediate;};
PingTarget target{};
std::atomic<uint8_t> disconnectReason{0};
std::atomic<uint32_t> ipEvents{0},disconnectEvents{0};
enum class CommandKind { PICK,JOIN,CANCEL,LEAVE };
struct Command {
  CommandKind kind=CommandKind::PICK;
  uint32_t request=0;
  AccessPoint ap;
  char passkey[WLAN_PASSKEY_MAX+1]={};
  bool scanLan=true;
};
Command command;
SemaphoreHandle_t commandLock;
portScan::Scanner portScanner;
struct PortScanCommand {
  portScan::Target target;
  uint32_t start=0,stop=0,pageFor=0,page=0;
  portScan::Mode mode=portScan::Mode::Quick;
  bool discard=false;
  char label[SD_PORT_LABEL_SIZE]={};
};
PortScanCommand scanCommand;
std::atomic<bool> portScanPending{false};
std::atomic<bool> portScanHold{false};
uint32_t portScanIssued=0,portScanPage=0,portScanLinkEvent=0;
struct PortRun {
  uint32_t id=0,tested=0;
  portScan::Target network;
  portScan::Mode mode=portScan::Mode::Quick;
  bool archive=false;
};
PortRun portRun;
std::unique_ptr<uint32_t[]> inventoryHosts;
uint32_t issued=0,ipBeforeJoin=0,dhcpAt=0;
uint32_t nextAttempt=0,joinAt=0,probeAt=0,scanAt=0,arpAt=0,nextPass=0,lastTarget=0;
uint32_t cursor=0,epochCounter=0;
int socketFd=-1,interfaceIndex=0;
uint16_t identifier=0,sequence=0;
LocalRange range;
struct Pending {uint32_t ip,sent;uint16_t seq;bool active;} pending[32]={};
struct ObservedHost {uint32_t ip;uint8_t mac[6];bool arp;};
ObservedHost known[256]={};int knownCount=0;
std::atomic<uint32_t> arpReady{0};
std::atomic<uint32_t> arpActivePass{0};
uint32_t arpPass=0;
uint8_t joiningBssid[6]={};
uint8_t pickBssid[6]={};
bool joinWithScan=true;
SavedSchedule savedSchedule;
SavedLogin manualLogin{};
enum SavedCameraPhase : uint8_t { CAMERA_JOB_IDLE,CAMERA_JOB_DISCOVER,CAMERA_JOB_FETCH,CAMERA_JOB_NEXT };
SavedCameraPhase cameraJob=CAMERA_JOB_IDLE;
uint32_t completedCameraOperation=0,scheduledCameraOperation=0;
uint32_t cameraJobStarted=0,linkStarted=0;
int scheduledCameraIndex=0;
char scheduledCameraLabel[17]={};
struct ArpResult {uint32_t ip,epoch,pass;uint8_t mac[6];};
struct ArpQuery {uint32_t own,mask,epoch,pass;int interfaceIndex;bool clear;};
QueueHandle_t arpResults;
uint32_t canonical(IPAddress ip) {return uint32_t(ip[0])<<24|uint32_t(ip[1])<<16|uint32_t(ip[2])<<8|ip[3];}
void write32(uint8_t *p,uint32_t n) {p[0]=n>>24;p[1]=n>>16;p[2]=n>>8;p[3]=n;}
bool localIP(uint32_t ip) {
  if(!ip || ip==status.ip || !status.mask || (ip&status.mask)!=(status.ip&status.mask)) return false;
  if(status.mask==0xFFFFFFFE) return true;
  return ip!=(status.ip&status.mask) && ip!=((status.ip&status.mask)|~status.mask);
}
bool remember(uint32_t ip,const uint8_t *mac=nullptr) {
  for(int i=0;i<knownCount;++i) if(known[i].ip==ip) {
    if(!mac || (known[i].arp && !memcmp(mac,known[i].mac,sizeof(known[i].mac)))) return false;
    memcpy(known[i].mac,mac,sizeof(known[i].mac));
    known[i].arp=true;
    return true;
  }
  if(knownCount>=256) return false;
  ObservedHost &host=known[knownCount++];
  host.ip=ip;host.arp=mac!=nullptr;
  if(mac) memcpy(host.mac,mac,sizeof(host.mac));
  ++status.hosts;
  return true;
}
void arpCallback(void *context) {
  auto *query=static_cast<ArpQuery *>(context);
  if(query->pass!=arpActivePass.load()) {delete query;return;}
  if(query->clear) {
    for(netif *iface=netif_list;iface;iface=iface->next)
      if(netif_get_index(iface)==query->interfaceIndex) etharp_cleanup_netif(iface);
    arpReady.store(query->pass);delete query;return;
  }
  for(size_t i=0;i<ARP_TABLE_SIZE;++i) {
    ip4_addr_t *ip;netif *iface;eth_addr *mac;
    if(!etharp_get_entry(i,&ip,&iface,&mac) || netif_get_index(iface)!=query->interfaceIndex) continue;
    uint32_t address=lwip_ntohl(ip4_addr_get_u32(ip));
    if(address==query->own || (address&query->mask)!=(query->own&query->mask)) continue;
    ArpResult result{};result.ip=address;result.epoch=query->epoch;result.pass=query->pass;memcpy(result.mac,mac->addr,6);
    xQueueSend(arpResults,&result,0);
  }
  delete query;
}
bool collectArp(bool clear=false) {
  auto *query=new(std::nothrow) ArpQuery{status.ip,status.mask,status.epoch,arpPass,interfaceIndex,clear};
  if(!query) return false;
  if(tcpip_try_callback(arpCallback,query)!=ERR_OK) {delete query;return false;}
  return true;
}
void closeSocket() {if(socketFd>=0) {lwip_close(socketFd);socketFd=-1;}for(auto &p:pending) p.active=false;}
void disconnect(uint32_t now) {
  portScanner.stop(portScanner.status().id,portScan::Phase::LinkLost);
  status.portScan=portScanner.status();
  arpActivePass.store(0);
  if(status.phase==NET_SEARCH || status.phase==NET_PICKING) {
    esp_wifi_scan_stop();WiFi.scanDelete();
  }
  closeSocket();
  hostNamesEnd();
  cameraReset();status.camera={};
  cameraJob=CAMERA_JOB_IDLE;completedCameraOperation=scheduledCameraOperation=0;
  scheduledCameraIndex=0;scheduledCameraLabel[0]=0;
  memset(status.bssid,0,sizeof(status.bssid));
  esp_wifi_disconnect();
  if(status.manual || status.savedAutomatic) {
    wifi_config_t empty{};
    esp_wifi_set_config(WIFI_IF_STA,&empty);
  }
  status.savedAutomatic=false;
  erasePasskey(&manualLogin,sizeof(manualLogin));
  status.connected=false;status.busy=false;
  status.ip=status.mask=status.gateway=0;
  status.hosts=status.tested=status.total=0;
  status.prefix=0;status.limited=false;
  nextAttempt=now+15000;
}
void beginPass(uint32_t now) {
  range=localRange(status.ip,status.mask);status.prefix=range.prefix;status.limited=range.limited;
  status.tested=0;status.total=range.count;cursor=range.first;
  status.phase=NET_SCAN;status.busy=true;probeAt=now;scanAt=now;
  ++arpPass;arpActivePass.store(arpPass);knownCount=0;status.hosts=0;
  for(auto &p:pending) p.active=false;
  if(arpResults) xQueueReset(arpResults);
  if(!collectArp(true)) {status.phase=NET_ONLINE;status.busy=false;++status.failures;nextPass=now+30000;}
}
void sendProbe(uint32_t ip,uint32_t now) {
  if(socketFd<0 || !localIP(ip)) return;
  uint8_t packet[20]={8,0,0,0};
  uint16_t seq=++sequence;
  packet[4]=identifier>>8;packet[5]=identifier;packet[6]=seq>>8;packet[7]=seq;
  write32(packet+8,0x3044485A);write32(packet+12,now);write32(packet+16,status.epoch);
  uint16_t sum=internetChecksum(packet,sizeof(packet));packet[2]=sum>>8;packet[3]=sum;
  sockaddr_in destination{};destination.sin_family=AF_INET;destination.sin_addr.s_addr=lwip_htonl(ip);
  int result=lwip_sendto(socketFd,packet,sizeof(packet),0,reinterpret_cast<sockaddr *>(&destination),sizeof(destination));
  ++status.probes;
  if(result==sizeof(packet)) pending[seq%32]={ip,now,seq,true};
  else ++status.failures;
}
void receiveReplies(uint32_t now) {
  uint8_t bytes[128];sockaddr_in source{};socklen_t size=sizeof(source);
  for(int i=0;i<24;++i) {
    int length=lwip_recvfrom(socketFd,bytes,sizeof(bytes),MSG_DONTWAIT,reinterpret_cast<sockaddr *>(&source),&size);
    if(length<=0) break;
    uint32_t ip=lwip_ntohl(source.sin_addr.s_addr);EchoReply reply;
    if(!decodeEchoReply(bytes,length,identifier,status.epoch,ip,reply)) continue;
    Pending &p=pending[reply.sequence%32];
    if(!p.active || p.seq!=reply.sequence || p.ip!=ip || p.sent!=reply.sent || now-p.sent>3000 || !localIP(ip)) continue;
    p.active=false;++status.replies;
    if(remember(ip) && (status.manual || status.savedAutomatic)) sdObserveHost(joiningBssid,status.epoch,ip,nullptr);
    foundHost(status.bssid,arpPass,ip,status.epoch,nullptr,std::min(uint32_t(65534),now-p.sent),HOST_PING);
  }
}
void scanBackground(uint32_t now) {
  status.phase=NET_SEARCH;status.busy=true;status.tested=status.total=0;
  status.ssid[0]=0;status.channel=0;joinAt=now;
  if(WiFi.scanNetworks(true,true,true,160)!=WIFI_SCAN_RUNNING) {
    status.phase=NET_FAILED;status.busy=false;nextAttempt=now+30000;++status.failures;
  }
}
ApSecurity securityFor(uint8_t auth) {
  switch(auth) {
    case WIFI_AUTH_OPEN:return AP_OPEN;
    case WIFI_AUTH_WPA_PSK:return AP_WPA;
    case WIFI_AUTH_WPA2_PSK:return AP_WPA2;
    case WIFI_AUTH_WPA_WPA2_PSK:return AP_WPA_WPA2;
    case WIFI_AUTH_WPA3_PSK:return AP_WPA3;
    case WIFI_AUTH_WPA2_WPA3_PSK:return AP_WPA2_WPA3;
    default:return AP_UNSUPPORTED;
  }
}
const wifi_ap_record_t *observedAP(int index) {
  auto *record=static_cast<const wifi_ap_record_t *>(WiFiScanClass::getScanInfoByIndex(index));
  if(record) sdObserveWifi(record->bssid,record->ssid,strnlen(reinterpret_cast<const char *>(record->ssid),32),record->primary,record->rssi);
  return record;
}
bool wpa2Capable(ApSecurity security) {
  return security==AP_WPA2 || security==AP_WPA2_WPA3 || security==AP_WPA_WPA2;
}
void setAccessPoint(AccessPoint &ap,const wifi_ap_record_t &record) {
  memcpy(ap.ssid,record.ssid,32);ap.ssid[32]=0;
  memcpy(ap.bssid,record.bssid,6);
  ap.channel=record.primary;ap.rssi=record.rssi;ap.security=securityFor(record.authmode);
}
void readAccessPoints(int count) {
  // ESP-IDF returns scan records in descending RSSI order.
  for(int i=0;i<count;++i) {
    auto *record=observedAP(i);
    if(!record || !record->ssid[0]) continue;
    bool duplicate=false;
    for(int j=0;j<status.apCount;++j) duplicate |= !memcmp(status.aps[j].bssid,record->bssid,6);
    if(duplicate) continue;
    if(status.apCount==AP_LIMIT) {status.apLimited=true;continue;}
    setAccessPoint(status.aps[status.apCount++],*record);
  }
}
void failManual(uint32_t now,NetError error) {
  disconnect(now);
  status.phase=NET_FAILED;status.error=error;
  ++status.failures;
}
void wifiEvent(WiFiEvent_t event,WiFiEventInfo_t info) {
  if(event==ARDUINO_EVENT_WIFI_STA_GOT_IP) ++ipEvents;
  if(event==ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    ++disconnectEvents;
    if(info.wifi_sta_disconnected.reason!=WIFI_REASON_ASSOC_LEAVE)
      disconnectReason.store(info.wifi_sta_disconnected.reason);
  }
}
NetError joinError(uint8_t reason) {
  switch(reason) {
    case WIFI_REASON_NO_AP_FOUND:case WIFI_REASON_BEACON_TIMEOUT:return NET_AP_MISSING;
    case WIFI_REASON_AUTH_FAIL:case WIFI_REASON_AUTH_EXPIRE:case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:case WIFI_REASON_MIC_FAILURE:case WIFI_REASON_802_1X_AUTH_FAILED:
      return NET_AUTH_ERROR;
    default:return NET_ASSOC_ERROR;
  }
}
bool startPinnedJoin(const Command &request,uint32_t now) {
  const AccessPoint &ap=request.ap;
  if(!ap.ssid[0] || ap.channel<1 || ap.channel>13 || ap.security>=AP_UNSUPPORTED ||
    (ap.security!=AP_OPEN && !wlanPasskeyValid(request.passkey))) return false;
  memcpy(status.ssid,ap.ssid,sizeof(status.ssid));
  memcpy(joiningBssid,ap.bssid,sizeof(joiningBssid));
  status.channel=ap.channel;status.phase=NET_JOIN;status.busy=true;joinAt=now;
  wifi_config_t config{};
  auto &sta=config.sta;
  memcpy(sta.ssid,ap.ssid,strnlen(ap.ssid,sizeof(sta.ssid)));
  if(ap.security!=AP_OPEN) memcpy(sta.password,request.passkey,strlen(request.passkey));
  sta.bssid_set=true;
  memcpy(sta.bssid,ap.bssid,sizeof(sta.bssid));
  sta.channel=ap.channel;sta.scan_method=WIFI_ALL_CHANNEL_SCAN;
  sta.threshold.authmode=ap.security==AP_OPEN?WIFI_AUTH_OPEN:
    ap.security==AP_WPA3?WIFI_AUTH_WPA3_PSK:
    ap.security==AP_WPA || ap.security==AP_WPA_WPA2?WIFI_AUTH_WPA_PSK:WIFI_AUTH_WPA2_PSK;
  sta.pmf_cfg.capable=true;sta.pmf_cfg.required=ap.security==AP_WPA3;
  esp_err_t result=esp_wifi_set_config(WIFI_IF_STA,&config);
  erasePasskey(sta.password,sizeof(sta.password));
  ipBeforeJoin=ipEvents.load();disconnectReason.store(0);
  return result==ESP_OK && esp_wifi_connect()==ESP_OK;
}
uint32_t postCommand(CommandKind kind,const AccessPoint *ap=nullptr,const char *passkey=nullptr,bool scanLan=true) {
  xSemaphoreTake(commandLock,portMAX_DELAY);
  erasePasskey(command.passkey,sizeof(command.passkey));
  if(passkey) memcpy(command.passkey,passkey,strnlen(passkey,WLAN_PASSKEY_MAX));
  if(ap) command.ap=*ap;
  command.scanLan=scanLan;
  command.kind=kind;command.request=++issued;
  uint32_t request=issued;
  commandPending.store(true);
  xSemaphoreGive(commandLock);
  return request;
}
bool processCommand(uint32_t now) {
  if(!commandPending.load()) return false;
  xSemaphoreTake(commandLock,portMAX_DELAY);
  Command request=command;
  erasePasskey(command.passkey,sizeof(command.passkey));
  commandPending.store(false);
  xSemaphoreGive(commandLock);

  status.request=request.request;status.error=NET_OK;
  status.scanPaused=false;scanPaused.store(false);rescan.store(false);
  bool reuseScan=request.kind==CommandKind::PICK &&
    ((status.phase==NET_PICKING && !memcmp(request.ap.bssid,pickBssid,6)) ||
     (status.phase==NET_SEARCH && !hasHostMac(request.ap.bssid)));
  if(!reuseScan && (status.busy || status.connected)) disconnect(now);
  status.manual=request.kind!=CommandKind::LEAVE;
  switch(request.kind) {
    case CommandKind::PICK:
      status.apCount=0;status.apLimited=false;
      status.phase=NET_PICKING;status.busy=true;
      if(!reuseScan) {
        joinAt=now;
        memcpy(pickBssid,request.ap.bssid,6);
        const uint8_t *filter=hasHostMac(pickBssid)?pickBssid:nullptr;
        if(WiFi.scanNetworks(true,false,true,180,0,nullptr,filter)!=WIFI_SCAN_RUNNING) failManual(now,NET_AP_SCAN_ERROR);
      }
      break;
    case CommandKind::JOIN:
      joinWithScan=request.scanLan;
      if(!startPinnedJoin(request,now)) failManual(now,NET_ASSOC_ERROR);
      else if(joinWithScan && wpa2Capable(ApSecurity(request.ap.security))) {
        memcpy(manualLogin.bssid,request.ap.bssid,6);
        memcpy(manualLogin.passkey,request.passkey,sizeof(manualLogin.passkey));
      }
      break;
    case CommandKind::CANCEL:
      status.phase=NET_AP_LIST;status.ssid[0]=0;
      break;
    case CommandKind::LEAVE:
      status.phase=NET_WAIT;status.ssid[0]=0;status.apCount=0;
      nextAttempt=now+15000;
      break;
  }
  erasePasskey(request.passkey,sizeof(request.passkey));
  return true;
}
bool startDiscovery(uint32_t now) {
  status.ip=canonical(WiFi.localIP());status.mask=canonical(WiFi.subnetMask());
  status.gateway=canonical(WiFi.gatewayIP());status.channel=WiFi.channel();
  const LocalRange subnet=localRange(status.ip,status.mask);
  if(!subnet.prefix) return false;
  if(status.manual && !joinWithScan) {
    status.connected=true;status.epoch=++epochCounter;status.prefix=subnet.prefix;
    memcpy(status.bssid,joiningBssid,sizeof(status.bssid));
    status.phase=NET_ONLINE;status.busy=false;status.scanPaused=true;scanPaused.store(true);
    return true;
  }
  auto *iface=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  interfaceIndex=iface?esp_netif_get_netif_impl_index(iface):0;
  if(interfaceIndex<=0) return false;
  socketFd=lwip_socket(AF_INET,SOCK_RAW,IPPROTO_ICMP);
  if(socketFd<0) return false;
  sockaddr_in local{};local.sin_family=AF_INET;local.sin_addr.s_addr=lwip_htonl(status.ip);
  if(lwip_bind(socketFd,reinterpret_cast<sockaddr *>(&local),sizeof(local))<0) return false;
  status.connected=true;status.epoch=++epochCounter;
  memcpy(status.bssid,joiningBssid,sizeof(status.bssid));
  linkStarted=now;
  if(status.manual || status.savedAutomatic)
    hostNamesBegin(status.ip,status.mask,canonical(WiFi.dnsIP(0)),canonical(WiFi.dnsIP(1)));
  beginPass(now);
  return true;
}
void countCameras(const CameraState &camera) {
  status.cameraCandidates=camera.count;
  status.cameraNamed=0;
  for(int i=0;i<camera.count;++i) if(camera.sources[i]&CAM_HOSTNAME) ++status.cameraNamed;
}
void updateCameras(uint32_t now,bool automatic) {
  cameraTick(now,status.epoch,status.ip,status.mask);
  const CameraState &camera=cameraState();
  if(camera.operation && camera.operation!=completedCameraOperation && (camera.phase==CAM_DISCOVERED ||
    camera.phase==CAM_IMAGE || camera.phase==CAM_ERROR)) {
    if(!camera.targetIp) {
      SavedCamera profile;
      status.cameraProfiles=0;
      for(int i=0;sdCameraProfile(status.bssid,i,profile);++i) {
        if(cameraPeer(profile.cameraIp,status.ip,status.mask) && cameraPeer(profile.url.ip,status.ip,status.mask)) {
          cameraNoteCandidate(profile.cameraIp,CAM_CONFIGURED);++status.cameraProfiles;
        }
        erasePasskey(profile.url.path,sizeof(profile.url.path));
      }
      for(int i=0;i<status.cameraMarks.size();++i) {
        const auto &mark=status.cameraMarks[i];
        if((mark.sources&CAM_HOSTNAME) && now-mark.seen<=now-linkStarted && !memcmp(mark.bssid,status.bssid,6))
          cameraNoteCandidate(mark.ip,CAM_HOSTNAME);
      }
      for(int i=0;i<camera.count;++i) {
        uint8_t sources=camera.sources[i];
        if(sources&(CAM_ONVIF|CAM_SSDP|CAM_CONFIGURED|CAM_HOSTNAME))
          status.cameraMarks.observe(status.bssid,camera.addresses[i],now,sources);
        if(sources&(CAM_ONVIF|CAM_SSDP|CAM_RTSP|CAM_CONFIGURED)) sdObserveCamera(status.bssid,camera.addresses[i],sources);
      }
      ++status.cameraDiscoveryPasses;countCameras(camera);
    } else {
      if(sdCameraBusy() && sdStorageStatus().phase==SD_READY) return;
      CameraImage *image=camera.phase==CAM_IMAGE?cameraShareImage(camera.operation):nullptr;
      ++status.cameraChecks;
      if(image) ++status.cameraSuccesses;
      status.cameraMarks.checked(status.bssid,camera.targetIp,now,image!=nullptr);
      sdRecordCameraCheck(status.bssid,camera,automatic?scheduledCameraLabel:"manual",automatic,image);
      if(image) image->release();
    }
    completedCameraOperation=camera.operation;
  }
  status.camera=camera;
}
bool runSavedCameras(uint32_t now) {
  if(sdStorageStatus().phase!=SD_READY) return false;
  updateCameras(now,true);
  if(cameraJob==CAMERA_JOB_IDLE) {
    scheduledCameraOperation=cameraDiscover(status.epoch);
    cameraJobStarted=now;
    cameraJob=CAMERA_JOB_DISCOVER;
  } else if(cameraJob==CAMERA_JOB_DISCOVER && completedCameraOperation==scheduledCameraOperation &&
    (!hostNamesPending() || now-cameraJobStarted>=5500)) {
    hostNamesEnd();
    cameraJob=CAMERA_JOB_NEXT;
  } else if(cameraJob==CAMERA_JOB_FETCH && completedCameraOperation==scheduledCameraOperation && !sdCameraBusy()) {
    CameraImage *image=cameraTakeImage(scheduledCameraOperation);
    if(image) image->release();
    cameraJob=CAMERA_JOB_NEXT;
  }
  if(cameraJob==CAMERA_JOB_NEXT && !sdCameraBusy()) {
    SavedCamera profile;
    if(!sdCameraProfile(status.bssid,scheduledCameraIndex++,profile)) return false;
    memcpy(scheduledCameraLabel,profile.label,sizeof(scheduledCameraLabel));
    scheduledCameraOperation=cameraFetch(status.epoch,profile.url,profile.cameraIp);
    erasePasskey(profile.url.path,sizeof(profile.url.path));
    cameraJob=CAMERA_JOB_FETCH;
  }
  status.busy=true;
  return true;
}
void tickPinnedJoin(uint32_t now) {
  wifi_ap_record_t ap{};
  bool linked=esp_wifi_sta_get_ap_info(&ap)==ESP_OK && !memcmp(ap.bssid,joiningBssid,6);
  if(linked) {
    if(status.phase==NET_JOIN) {status.phase=NET_DHCP;dhcpAt=now;}
    if(ipEvents.load()!=ipBeforeJoin && WiFi.status()==WL_CONNECTED && canonical(WiFi.localIP())) {
      if(!startDiscovery(now)) failManual(now,NET_DISCOVERY_ERROR);
      else if(manualLogin.passkey[0]) {
        sdRememberLogin(manualLogin.bssid,manualLogin.passkey);
        savedSchedule.attempted(manualLogin.bssid,now);
        erasePasskey(&manualLogin,sizeof(manualLogin));
      }
    } else if(now-dhcpAt>=15000) failManual(now,NET_DHCP_TIMEOUT);
    return;
  }
  uint8_t reason=disconnectReason.load();
  if(reason) failManual(now,joinError(reason));
  else if(status.phase==NET_DHCP) failManual(now,NET_LINK_LOST);
  else if(now-joinAt>=12000) failManual(now,NET_ASSOC_ERROR);
}
void chooseBackgroundAP(int count,uint32_t now) {
  Command preferred{};
  bool selected=false;
  uint32_t longest=0;
  for(int i=0;i<count;++i) {
    auto *record=observedAP(i);
    if(!record || !record->ssid[0] || record->primary<1 || record->primary>13) continue;
    uint32_t elapsed=savedSchedule.elapsed(record->bssid,now);
    if(!wpa2Capable(securityFor(record->authmode)) || elapsed<SavedSchedule::INTERVAL_MS || elapsed<=longest ||
      !sdLookupLogin(record->bssid,preferred.passkey)) continue;
    longest=elapsed;
    setAccessPoint(preferred.ap,*record);
    selected=true;
  }
  WiFi.scanDelete();
  if(selected) {
    status.savedAutomatic=true;
    preferred.ap.security=AP_WPA2;
    savedSchedule.attempted(preferred.ap.bssid,now);
    if(!startPinnedJoin(preferred,now)) failManual(now,NET_ASSOC_ERROR);
  } else {
    status.phase=NET_WAIT;status.busy=false;nextAttempt=now+30000;
  }
  erasePasskey(preferred.passkey,sizeof(preferred.passkey));
}

PortLogRow portLogRow(PortLogEvent event,const portScan::Target &target) {
  PortLogRow row;
  row.id=portRun.id;row.mode=portRun.mode;row.target=target;row.event=event;
  return row;
}

void reportPortFinding(const portScan::Target &target,uint16_t port,portScan::Service service) {
  if(portRun.mode==portScan::Mode::Inventory) {
    auto &inventory=status.portInventory;
    ++inventory.open;
    if(inventory.count<portScan::ROWS) ++inventory.count;
    for(int i=inventory.count-1;i>0;--i) inventory.recent[i]=inventory.recent[i-1];
    inventory.recent[0].ip=target.ip;
    inventory.recent[0].match.port=port;inventory.recent[0].match.service=service;
  }
  if(!portRun.archive) return;
  auto row=portLogRow(PortLogEvent::Finding,target);
  row.match.port=port;row.match.service=service;
  sdAppendPortLog(row);
}

void startInventoryHost(uint32_t now) {
  auto &inventory=status.portInventory;
  portScan::Target target=portRun.network;
  target.ip=inventoryHosts[inventory.finished];inventory.currentIp=target.ip;
  portScanner.start(portRun.id,target,status.ip,false,now,reportPortFinding);
}

void finishPortHost(uint32_t now,bool continueInventory) {
  using portScan::Phase;
  const auto &scan=portScanner.status();
  const auto phase=scan.phase;
  const auto &target=portScanner.target();
  if(portRun.archive) {
    auto row=portLogRow(PortLogEvent::HostEnd,target);
    row.phase=phase;row.tested=scan.tested;row.total=scan.total;row.open=scan.open;
    sdAppendPortLog(row);
  }
  portRun.tested+=scan.tested;
  const bool batch=portRun.mode==portScan::Mode::Inventory;
  auto &inventory=status.portInventory;
  if(batch && phase==Phase::Complete) {
    ++inventory.finished;
    if(continueInventory && inventory.finished<inventory.total) {startInventoryHost(now);return;}
  }
  if(batch) {inventory.phase=phase;inventory.currentIp=0;inventoryHosts.reset();}
  if(portRun.archive) {
    auto row=portLogRow(PortLogEvent::End,portRun.network);
    row.phase=phase;row.tested=portRun.tested;
    row.total=batch?inventory.total*portScan::PortOrder().total():scan.total;
    row.open=batch?inventory.open:scan.open;
    sdAppendPortLog(row);
  }
  portRun={};
}

bool tickPortScanner(uint32_t now) {
  using portScan::Phase;
  using portScan::Mode;
  if(!portScanPending.load() && !portRun.id) return false;
  PortScanCommand pending;
  if(portScanPending.load()) {
    xSemaphoreTake(commandLock,portMAX_DELAY);
    pending=scanCommand;
    scanCommand={};
    portScanPending.store(false);
    xSemaphoreGive(commandLock);
  }

  const uint32_t linkEvent=disconnectEvents.load();
  wifi_ap_record_t ap{};
  bool linked=status.connected && WiFi.status()==WL_CONNECTED && canonical(WiFi.localIP())==status.ip &&
    canonical(WiFi.subnetMask())==status.mask && esp_wifi_sta_get_ap_info(&ap)==ESP_OK &&
    !memcmp(ap.bssid,status.bssid,sizeof(status.bssid));
  if(pending.start) {
    if(portRun.id) {portScanner.stop(portRun.id,Phase::Stopped);finishPortHost(now,false);}
    portScanPage=0;
    portScanLinkEvent=linkEvent;
    bool batch=pending.mode==Mode::Inventory;
    auto session=pending.target;
    if(batch) session.ip=status.ip;
    const bool sameLan=linked && portScan::onSession(session,status.epoch,status.bssid);
    if(batch) {
      auto &inventory=status.portInventory;
      inventory={};inventory.id=pending.start;inventory.phase=Phase::Unavailable;
      if(sameLan && status.phase==NET_ONLINE && knownCount) {
        inventoryHosts.reset(new(std::nothrow) uint32_t[knownCount]);
        if(inventoryHosts) {
          for(int i=0;i<knownCount;++i) if(localIP(known[i].ip)) inventoryHosts[inventory.total++]=known[i].ip;
          std::sort(inventoryHosts.get(),inventoryHosts.get()+inventory.total);
          if(inventory.total) inventory.phase=Phase::Running;
          else inventoryHosts.reset();
        } else inventory.phase=Phase::ResourceError;
      }
    }
    const bool valid=batch?status.portInventory.phase==Phase::Running:
      sameLan && localIP(pending.target.ip) && discoveredPortTarget(pending.target);
    if(valid) {
      portRun.id=pending.start;portRun.network=pending.target;portRun.mode=pending.mode;
      auto row=portLogRow(PortLogEvent::Begin,pending.target);
      memcpy(row.label,pending.label,sizeof(row.label));
      portRun.archive=sdBeginPortLog(row);
      if(batch) startInventoryHost(now);
      else portScanner.start(pending.start,pending.target,status.ip,pending.mode==Mode::Full,now,reportPortFinding);
    } else if(!batch) {
      portScanner.start(pending.start,pending.target,status.ip,pending.mode==Mode::Full,now);
      portScanner.stop(pending.start,Phase::Unavailable);
    }
  }
  if(pending.stop) {
    portScanner.stop(pending.stop,Phase::Stopped);
  }
  if(pending.pageFor && pending.pageFor==portScanner.status().id) portScanPage=pending.page;
  if(portRun.id) {
    const bool sessionAlive=linked && portScanLinkEvent==disconnectEvents.load();
    if(!sessionAlive) portScanner.stop(portRun.id,Phase::LinkLost);
    if(sdPortLogStatus(portRun.id)!=PortLogStatus::Writing || sdPortLogHasRoom()) {
      portScanner.tick(now,status.epoch,ap.bssid);
    }
    if(portScanner.status().phase!=Phase::Running) finishPortHost(now,sessionAlive);
  }
  if(pending.stop && pending.discard) portScanner.clear(pending.stop);
  const auto &latest=portScanner.status();
  if(latest.id!=status.portScan.id || latest.tested!=status.portScan.tested || latest.open!=status.portScan.open ||
    pending.pageFor) portScanner.showPage(portScanPage);
  status.portScan=latest;
  return portRun.id!=0;
}
}
bool networkBegin(HostCallback callback,HostNameCallback nameCallback,HostScanCallback scanCallback,
                  PortScanTargetCallback portScanTargetCallback) {
  foundHost=callback;foundName=nameCallback;arpResults=xQueueCreate(32,sizeof(ArpResult));
  completedHostScan=scanCallback;discoveredPortTarget=portScanTargetCallback;
  commandLock=xSemaphoreCreateMutex();
  if(!arpResults || !commandLock || !cameraBegin() || esp_wifi_set_storage(WIFI_STORAGE_RAM)!=ESP_OK) return false;
  WiFi.onEvent(wifiEvent);
  nextAttempt=millis()+12000;identifier=uint16_t(esp_random());
  return true;
}
bool networkNeedsRadio(uint32_t now,bool allowed,bool immediate) {
  if(status.manual || commandPending.load() || portScanPending.load() ||
    status.portScan.phase==portScan::Phase::Running || (status.connected && networkPortScanHoldingLink())) return true;
  if(!enabled.load() || !allowed || !sdStorageStatus().logins) return status.connected || status.busy;
  return status.busy || (!status.connected && (rescan.load() || immediate || int32_t(now-nextAttempt)>=0)) ||
    (status.connected && (rescan.load() || int32_t(now-nextPass)>=0));
}
void networkTick(uint32_t now,bool allowed,bool immediate,bool held,bool reserved) {
  status.enabled=enabled.load();
  if(!reserved && commandPending.load()) return;
  if(reserved && processCommand(now)) return;
  if(tickPortScanner(now)) return;
  const bool keepPortLink=status.connected && networkPortScanHoldingLink();
  if(status.savedAutomatic && sdSnapshotReviewing()) {
    disconnect(now);status.phase=NET_WAIT;return;
  }
  if(status.manual) {
    if(status.phase==NET_PICKING) {
      int count=WiFi.scanComplete();
      if(count==WIFI_SCAN_RUNNING) return;
      if(count<0) {failManual(now,NET_AP_SCAN_ERROR);return;}
      readAccessPoints(count);WiFi.scanDelete();
      status.phase=NET_AP_LIST;status.busy=false;
    }
    if(status.phase==NET_JOIN || status.phase==NET_DHCP) {tickPinnedJoin(now);return;}
    if(!status.connected) return;
  }
  // HOLD stops application probes/receives while preserving a usable DHCP link.
  if(!status.manual && held && status.enabled && status.connected) return;
  if(!status.manual && (!status.enabled || (!allowed && !keepPortLink))) {
    if(status.connected || status.busy) disconnect(now);
    status.phase=status.enabled?NET_WAIT:NET_DISABLED;return;
  }
  if(!status.manual && !sdStorageStatus().logins) {
    if(status.connected || status.busy) disconnect(now);
    status.phase=NET_NO_SAVED;return;
  }
  if(status.connected && (WiFi.status()!=WL_CONNECTED || canonical(WiFi.localIP())!=status.ip || canonical(WiFi.subnetMask())!=status.mask)) {
    if(status.manual) failManual(now,NET_LINK_LOST);
    else {disconnect(now);status.phase=NET_FAILED;++status.failures;}
    return;
  }
  if(status.manual) {
    updateCameras(now,false);
    status.scanPaused=scanPaused.load();
    status.busy=!status.scanPaused && status.phase==NET_SCAN;
    if(status.scanPaused) return;
  }
  bool requested=rescan.exchange(false);
  if(!status.connected && !status.busy && (requested || int32_t(now-nextAttempt)>=0)) scanBackground(now);
  if(status.phase==NET_SEARCH) {
    int n=WiFi.scanComplete();
    if(n==WIFI_SCAN_RUNNING && now-joinAt<10000) return;
    if(n<0) {esp_wifi_scan_stop();WiFi.scanDelete();status.phase=NET_FAILED;status.busy=false;++status.failures;nextAttempt=now+30000;return;}
    chooseBackgroundAP(n,now);
    return;
  }
  if(status.phase==NET_JOIN || status.phase==NET_DHCP) {
    tickPinnedJoin(now);
    return;
  }
  if(!status.connected) return;
  if(requested && status.manual) beginPass(now);
  if(arpReady.load()!=arpPass && status.phase==NET_SCAN) return;
  receiveReplies(now);
  if(now-arpAt>=250 && arpResults) {collectArp();arpAt=now;}
  ArpResult arp;
  while(arpResults && xQueueReceive(arpResults,&arp,0)==pdTRUE) {
    if(arp.epoch==status.epoch && arp.pass==arpPass && localIP(arp.ip) && hasHostMac(arp.mac) && remember(arp.ip,arp.mac)) {
      foundHost(status.bssid,arpPass,arp.ip,status.epoch,arp.mac,65535,HOST_ARP);
      if(status.manual || status.savedAutomatic) sdObserveHost(joiningBssid,status.epoch,arp.ip,arp.mac);
    }
  }
  if(status.manual || status.savedAutomatic) hostNamesTick(now,status.epoch,foundName);
  if(status.savedAutomatic && status.phase==NET_ONLINE && !keepPortLink && (!immediate || cameraJob!=CAMERA_JOB_IDLE)) {
    if(runSavedCameras(now)) return;
    disconnect(now);status.phase=NET_WAIT;return;
  }
  if(status.phase==NET_ONLINE && ((!status.manual && requested) || int32_t(now-nextPass)>=0)) beginPass(now);
  if(status.phase==NET_SCAN) {
    if(cursor<=range.last && status.total && now-probeAt>=80) {
      if(cursor==status.ip) ++cursor;
      if(cursor<=range.last) {sendProbe(cursor++,now);++status.tested;}
      probeAt=now;
    }
    if(!status.total || (cursor>range.last && now-probeAt>1200)) {
      completedHostScan(status.bssid,arpPass);
      status.phase=NET_ONLINE;status.busy=false;nextPass=now+60000;
    }
  }
  xSemaphoreTake(commandLock,portMAX_DELAY);
  PingTarget requestedTarget=target;
  target.immediate=false;
  xSemaphoreGive(commandLock);
  if(requestedTarget.epoch==status.epoch && localIP(requestedTarget.ip) && (requestedTarget.immediate || now-lastTarget>=1000)) {
    sendProbe(requestedTarget.ip,now);lastTarget=now;
  }
}
void networkResolveHost(uint32_t ip,uint32_t epoch,uint32_t now,bool macChanged) {
  if((status.manual || status.savedAutomatic) && status.connected && epoch==status.epoch && localIP(ip))
    hostNamesQueue(ip,now,macChanged);
}
void networkNoteCameraHostname(uint32_t ip,uint32_t epoch,const char *name,uint32_t now) {
  if(!status.connected || epoch!=status.epoch || !localIP(ip) || !c200Hostname(name)) return;
  status.cameraMarks.observe(status.bssid,ip,now,CAM_HOSTNAME);
  const auto &camera=cameraState();
  if(camera.phase==CAM_DISCOVERED) {cameraNoteCandidate(ip,CAM_HOSTNAME);countCameras(camera);}
}
const NetworkState &networkState() {return status;}
void networkClearCameraMarks() {status.cameraMarks.clear();}
void networkEnable(bool enable) {enabled.store(enable);}
void networkRescan() {rescan.store(true);}
void networkTrack(uint32_t ip,uint32_t epoch) {
  xSemaphoreTake(commandLock,portMAX_DELAY);
  target={ip,epoch,ip!=0};
  xSemaphoreGive(commandLock);
}
uint32_t networkPickAP(const uint8_t *bssid) {
  AccessPoint filter;
  if(bssid) memcpy(filter.bssid,bssid,6);
  return postCommand(CommandKind::PICK,&filter);
}
uint32_t networkJoinAP(const AccessPoint &ap,const char *passkey,bool scanLan) {
  return postCommand(CommandKind::JOIN,&ap,passkey,scanLan);
}
uint32_t networkCancelJoin() {return postCommand(CommandKind::CANCEL);}
uint32_t networkLeave() {return postCommand(CommandKind::LEAVE);}
void networkPauseScan(bool pause) {scanPaused.store(pause);}

static uint32_t startPortRun(const portScan::Target &target,portScan::Mode mode,const char *label) {
  if(!commandLock) return 0;
  xSemaphoreTake(commandLock,portMAX_DELAY);
  if(++portScanIssued==0) ++portScanIssued;
  const uint32_t id=portScanIssued;
  scanCommand.target=target;scanCommand.mode=mode;scanCommand.start=id;
  snprintf(scanCommand.label,sizeof(scanCommand.label),"%s",label?label:"");
  portScanPending.store(true);
  xSemaphoreGive(commandLock);
  return id;
}

uint32_t networkStartPortScan(const portScan::Target &target,bool full,const char *label) {
  return startPortRun(target,full?portScan::Mode::Full:portScan::Mode::Quick,label);
}

uint32_t networkStartPortInventory(const portScan::Target &lan,const char *label) {
  return startPortRun(lan,portScan::Mode::Inventory,label);
}

void networkStopPortScan(uint32_t id,bool discard) {
  if(!id || !commandLock) return;
  xSemaphoreTake(commandLock,portMAX_DELAY);
  scanCommand.stop=id;scanCommand.discard=discard;
  portScanPending.store(true);
  xSemaphoreGive(commandLock);
}

void networkPortScanPage(uint32_t id,uint32_t page) {
  if(!id || !commandLock) return;
  xSemaphoreTake(commandLock,portMAX_DELAY);
  scanCommand.pageFor=id;scanCommand.page=page;
  portScanPending.store(true);
  xSemaphoreGive(commandLock);
}

void networkHoldPortScanLink(bool hold) {portScanHold.store(hold);}
bool networkPortScanHoldingLink() {return portScanHold.load();}
