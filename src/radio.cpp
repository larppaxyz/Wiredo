#include "radio.h"
#include "mac_vendor.h"
#include "sd_storage.h"
#include <WiFi.h>
#include <esp_wifi.h>
#include <NimBLEDevice.h>
#include <atomic>
#include <algorithm>

namespace {
constexpr uint32_t ALL_LISTEN_WINDOW_MS=4200;
struct Event {
  uint8_t mac[6], radio,kind,channel;
  int8_t rssi;
  char name[33];
  struct {uint8_t bssid[6],ssidLength;bool advertised;} wifi;
};
QueueHandle_t events;
SemaphoreHandle_t snapshotLock;
RadioSnapshot working,published;
std::atomic<int> requestedMode{LISTEN_ALL};
std::atomic<uint8_t> requestedChannel{0};
std::atomic<bool> pauseRequested{false},channelLocked{false},clearRequested{false};
std::atomic<uint32_t> wifiFrames{0},bleFrames{0},drops{0};
NimBLEScan *ble;

void enqueue(const Event &e) {
  if(xQueueSend(events,&e,0)!=pdTRUE) drops.fetch_add(1);
}
void wifiReceive(void *buffer,wifi_promiscuous_pkt_type_t type) {
  if(type==WIFI_PKT_MISC || !buffer) return;
  auto *packet=static_cast<wifi_promiscuous_pkt_t *>(buffer);
  if(packet->rx_ctrl.rx_state!=0 || packet->rx_ctrl.sig_len<4) return;
  wifiFrames.fetch_add(1);
  FrameSource source{};
  // sig_len includes the four-byte FCS; parser never reads it as a header/tag.
  if(!parseFrameSource(packet->payload,packet->rx_ctrl.sig_len-4,source)) return;
  Event e{};memcpy(e.mac,source.mac,6);
  e.wifi.advertised=source.advertised;e.wifi.ssidLength=source.ssidLength;
  if(source.advertised) {
    memcpy(e.wifi.bssid,source.bssid,6);
    memcpy(e.name,source.ssid,source.ssidLength);
  }
  e.radio=0; e.kind=source.kind;
  e.rssi=packet->rx_ctrl.rssi; e.channel=packet->rx_ctrl.channel;
  enqueue(e);
}
class BleCallbacks: public NimBLEAdvertisedDeviceCallbacks {
  void onResult(NimBLEAdvertisedDevice *device) override {
    bleFrames.fetch_add(1);
    Event e{}; e.radio=1; e.kind=BLE_DEVICE; e.rssi=device->getRSSI();
    memcpy(e.mac,device->getAddress().getNative(),6);
    // NimBLE's native address is little endian; normalize display/hash order.
    for(int i=0;i<3;++i) std::swap(e.mac[i],e.mac[5-i]);
    if(device->haveName()) {
      std::string name=device->getName();
      size_t n=std::min(name.size(),sizeof(e.name)-1);
      for(size_t i=0;i<n;++i) e.name[i]=(uint8_t(name[i])>=32 && uint8_t(name[i])<=126)?name[i]:'?';
    }
    enqueue(e);
  }
} bleCallbacks;
int newContactSlot(bool host,uint32_t now) {
  constexpr int LAN_LIMIT=CONTACT_LIMIT-24;
  if(!host && working.count<CONTACT_LIMIT) return working.count++;
  int oldestRadio=-1,oldestHost=-1,hostCount=0;
  for(int i=0;i<working.count;++i) {
    const auto &c=working.contacts[i];
    int &oldest=c.radio==2?oldestHost:oldestRadio;
    if(c.radio==2) ++hostCount;
    if(oldest<0 || now-c.lastSeen>now-working.contacts[oldest].lastSeen) oldest=i;
  }
  // Keep space for live radio traffic and protect the LAN results from RF churn.
  if(host && hostCount==LAN_LIMIT) return oldestHost;
  if(working.count<CONTACT_LIMIT) return working.count++;
  return oldestRadio;
}
void hostReceive(const uint8_t *bssid,uint32_t scan,uint32_t ip,uint32_t epoch,
                 const uint8_t *mac,uint16_t latency,uint8_t method) {
  // LAN observations and scan completion run in order on the radio worker.
  uint32_t now=millis();
  int slot=-1;
  for(int i=0;i<working.count;++i) {
    const auto &c=working.contacts[i];
    if(c.radio==2 && c.ip==ip && !memcmp(c.lanBssid,bssid,6)) {slot=i;break;}
  }
  if(slot<0) {
    slot=newContactSlot(true,now);
    Contact &c=working.contacts[slot];c={};
    c.radio=2;c.kind=NETWORK_HOST;c.ip=ip;
    memcpy(c.lanBssid,bssid,6);++working.newNet;
  }
  Contact &c=working.contacts[slot];
  bool macChanged=false;
  if(c.networkEpoch!=epoch) {c.method=0;c.lastPing=0;c.latency=0;}
  c.networkEpoch=epoch;c.networkScan=scan;c.method|=method;
  if(method==HOST_PING) {c.latency=latency;c.lastPing=now;}
  else if(mac) {
    macChanged=hasHostMac(c.mac) && memcmp(c.mac,mac,6)!=0;
    if(macChanged) c.name[0]=0;
    memcpy(c.mac,mac,6);
  }
  c.lastSeen=now;++c.packets;
  networkResolveHost(ip,epoch,now,macChanged);
}
void hostScanComplete(const uint8_t *bssid,uint32_t scan) {
  int keep=0;
  for(int i=0;i<working.count;++i) {
    const auto &c=working.contacts[i];
    if(c.radio==2 && c.networkScan!=scan && !memcmp(c.lanBssid,bssid,6)) continue;
    if(keep!=i) working.contacts[keep]=c;
    ++keep;
  }
  working.count=keep;
}
bool discoveredPortTarget(const portScan::Target &target) {
  for(int i=0;i<working.count;++i) {
    const Contact &contact=working.contacts[i];
    if(contact.radio==2 && contact.ip==target.ip &&
      portScan::onSession(target,contact.networkEpoch,contact.lanBssid)) return true;
  }
  return false;
}
void hostNameReceive(uint32_t ip,uint32_t epoch,const char *name) {
  // Runs on this worker. A name updates an existing contact without creating
  // an observation or extending the visibility of a silent host.
  for(int i=0;i<working.count;++i) {
    Contact &contact=working.contacts[i];
    if(contact.radio==2 && contact.ip==ip && contact.networkEpoch==epoch) {
      snprintf(contact.name,sizeof(contact.name),"%s",name);
      networkNoteCameraHostname(ip,epoch,name,millis());
      return;
    }
  }
}
void applyEvent(const Event &e,uint32_t now) {
  if(!e.radio && e.wifi.advertised)
    sdObserveWifi(e.wifi.bssid,reinterpret_cast<const uint8_t *>(e.name),e.wifi.ssidLength,e.channel,e.rssi);
  int slot=-1;
  for(int i=0;i<working.count;++i)
    if(working.contacts[i].radio==e.radio && !memcmp(working.contacts[i].mac,e.mac,6)) {slot=i;break;}
  if(slot<0) {
    slot=newContactSlot(false,now);
    Contact &c=working.contacts[slot]; c={};
    memcpy(c.mac,e.mac,6); c.radio=e.radio; c.kind=e.kind;
    c.signal=c.previousSignal=e.rssi;
    if(e.radio==1) ++working.newBle;else ++working.newWifi;
  }
  Contact &c=working.contacts[slot];
  if(!e.radio && e.wifi.ssidLength) {
    for(int i=0;i<e.wifi.ssidLength;++i) {
      uint8_t ch=e.name[i];
      c.name[i]=ch>=32 && ch<=126?ch:'?';
    }
    c.name[e.wifi.ssidLength]=0;
  } else if(e.radio==1 && e.name[0]) memcpy(c.name,e.name,sizeof(c.name));
  if(e.kind==ACCESS_POINT || c.kind==PEER) c.kind=e.kind;
  c.rssi=e.rssi; c.previousSignal=c.signal;
  c.signal=c.signal*0.82f+e.rssi*0.18f;
  c.channel=e.channel; c.lastSeen=now; ++c.packets;
  if(!e.radio && e.channel>=1 && e.channel<=13 && working.channelActivity[e.channel]<65535)
    ++working.channelActivity[e.channel];
}
void scanComplete(NimBLEScanResults) {}
void task(void *) {
  int listener=-1,prevMode=-1;
  uint32_t switched=0,hopped=0,publishedAt=0,rateAt=millis();
  uint32_t previousWifi=0,previousBle=0;
  Event e;bool promiscuous=false;
  for(;;) {
    uint32_t now=millis();
    if(clearRequested.exchange(false)) {
      networkClearCameraMarks();
      working.count=0; working.newWifi=0; working.newBle=0;working.newNet=0;
      memset(working.channelActivity,0,sizeof(working.channelActivity));
      xQueueReset(events);
    }
    // Bounded work per pass keeps channel hopping and snapshots responsive.
    for(int i=0;i<256 && xQueueReceive(events,&e,0)==pdTRUE;++i) applyEvent(e,now);
    int m=requestedMode.load();
    bool netAllowed=!pauseRequested.load() && (m==LISTEN_NET || (m==LISTEN_ALL && !channelLocked.load()));
    bool netControl=networkNeedsRadio(now,netAllowed,m==LISTEN_NET);
    if(netControl && listener!=3) {
      if(promiscuous) {esp_wifi_set_promiscuous(false);promiscuous=false;}
      if(listener==1) ble->stop();
      listener=-1;
    }
    networkTick(now,netAllowed,m==LISTEN_NET,pauseRequested.load(),netControl);
    const NetworkState &net=networkState();
    working.network=net;
    uint8_t channel=requestedChannel.exchange(0);
    if(channel>=1 && channel<=13 && !net.connected && !net.busy) {
      working.channel=channel;
      if(listener==0 && esp_wifi_set_channel(channel,WIFI_SECOND_CHAN_NONE)!=ESP_OK) ++working.errors;
      hopped=now;
    }
    if(net.connected) working.channel=net.channel;
    const bool portLink=net.portScan.phase==portScan::Phase::Running || (net.connected && networkPortScanHoldingLink());
    int wanted=net.manual || portLink?3:pauseRequested.load()?-1:net.busy || m==LISTEN_NET?3:
      m==LISTEN_WIFI?0:m==LISTEN_BLE?1:(listener==0 || listener==1)?listener:0;
    if(!net.manual && !portLink && !pauseRequested.load() && !net.busy && m==LISTEN_ALL &&
      (listener==0 || listener==1) && now-switched>=ALL_LISTEN_WINDOW_MS) wanted=1-listener;
    if(!net.manual && !portLink && prevMode!=m && m==LISTEN_ALL && !pauseRequested.load() && !net.busy) wanted=0;
    prevMode=m;
    if(wanted!=listener) {
      if(promiscuous) {esp_wifi_set_promiscuous(false);promiscuous=false;}
      if(listener==1) ble->stop();
      listener=wanted;switched=now;
      if(listener==0 && !net.connected && esp_wifi_set_channel(working.channel,WIFI_SECOND_CHAN_NONE)!=ESP_OK) ++working.errors;
      if(listener==1 && !ble->start(0,scanComplete,false)) ++working.errors;
    }
    bool wantPromiscuous=listener==0 || (listener==3 && net.connected && !net.manual && !portLink);
    if(wantPromiscuous!=promiscuous) {
      if(esp_wifi_set_promiscuous(wantPromiscuous)!=ESP_OK) ++working.errors;
      else promiscuous=wantPromiscuous;
    }
    if(listener==0 && !net.connected && !net.busy && !channelLocked.load() && now-hopped>=180) {
      working.channel=working.channel%13+1;
      if(esp_wifi_set_channel(working.channel,WIFI_SECOND_CHAN_NONE)!=ESP_OK) ++working.errors;
      hopped=now;
    }
    working.wifiPackets=wifiFrames.load(); working.blePackets=bleFrames.load(); working.dropped=drops.load();
    if(now-rateAt>=1000) {
      uint32_t elapsed=now-rateAt;
      working.rateWifi=(working.wifiPackets-previousWifi)*1000/elapsed;
      working.rateBle=(working.blePackets-previousBle)*1000/elapsed;
      previousWifi=working.wifiPackets; previousBle=working.blePackets; rateAt=now;
    }
    working.listener=listener<0?2:listener; working.paused=listener<0;
    if(now-publishedAt>=60) {
      ++working.generation;
      xSemaphoreTake(snapshotLock,portMAX_DELAY); published=working; xSemaphoreGive(snapshotLock);
      publishedAt=now;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
}
bool radioBegin() {
  events=xQueueCreate(128,sizeof(Event)); snapshotLock=xSemaphoreCreateMutex();
  if(!events || !snapshotLock) {Serial.println("RF could not allocate event queue");return false;}
  WiFi.persistent(false);
  if(!WiFi.mode(WIFI_STA)) {Serial.println("RF could not start Wi-Fi station");return false;}
  WiFi.setAutoReconnect(false); WiFi.disconnect();

  wifi_country_t country={"FI",1,13,20,WIFI_COUNTRY_POLICY_MANUAL};
  if(esp_wifi_set_country(&country)!=ESP_OK) {Serial.println("RF could not configure region");return false;}
  wifi_promiscuous_filter_t filter{};
  filter.filter_mask=WIFI_PROMIS_FILTER_MASK_MGMT|WIFI_PROMIS_FILTER_MASK_DATA|WIFI_PROMIS_FILTER_MASK_CTRL;
  wifi_promiscuous_filter_t ctrl{}; ctrl.filter_mask=WIFI_PROMIS_CTRL_FILTER_MASK_ALL;
  if(esp_wifi_set_promiscuous_filter(&filter)!=ESP_OK || esp_wifi_set_promiscuous_ctrl_filter(&ctrl)!=ESP_OK ||
     esp_wifi_set_promiscuous_rx_cb(wifiReceive)!=ESP_OK) {Serial.println("RF could not configure packet listener");return false;}
  if(!networkBegin(hostReceive,hostNameReceive,hostScanComplete,discoveredPortTarget)) {Serial.println("RF could not start LAN worker");return false;}
  NimBLEDevice::init(""); ble=NimBLEDevice::getScan();
  ble->setActiveScan(false); ble->setInterval(70); ble->setWindow(60);
  ble->setAdvertisedDeviceCallbacks(&bleCallbacks,true); ble->setMaxResults(0);
  if(xTaskCreatePinnedToCore(task,"radio",8192,nullptr,1,nullptr,0)==pdPASS) return true;
  Serial.println("RF could not allocate radio task");
  return false;
}
void radioSetMode(int mode) {requestedMode.store(mode);}
void radioPause(bool pause) {pauseRequested.store(pause);}
void radioLockChannel(bool lock) {channelLocked.store(lock);}
void radioSetChannel(uint8_t channel) {requestedChannel.store(channel);}
void radioClear() {clearRequested.store(true);networkRescan();}
void radioSnapshot(RadioSnapshot &out) {
  xSemaphoreTake(snapshotLock,portMAX_DELAY); out=published; xSemaphoreGive(snapshotLock);
}
