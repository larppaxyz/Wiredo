#pragma once
#include <stdint.h>
#include "camera.h"
#include "camera_marks.h"
#include "port_scan.h"

enum NetPhase : uint8_t { NET_WAIT,NET_SEARCH,NET_JOIN,NET_SCAN,NET_ONLINE,NET_NO_SAVED,NET_FAILED,NET_DISABLED,
  NET_PICKING,NET_AP_LIST,NET_DHCP };
enum NetError : uint8_t { NET_OK,NET_AP_SCAN_ERROR,NET_AUTH_ERROR,NET_AP_MISSING,NET_ASSOC_ERROR,
  NET_DHCP_TIMEOUT,NET_LINK_LOST,NET_DISCOVERY_ERROR };
enum HostMethod : uint8_t { HOST_ARP=1,HOST_PING=2 };
enum ApSecurity : uint8_t { AP_OPEN,AP_WPA,AP_WPA2,AP_WPA_WPA2,AP_WPA3,AP_WPA2_WPA3,AP_UNSUPPORTED };
constexpr int AP_LIMIT=24;
struct AccessPoint {
  char ssid[33]={};
  uint8_t bssid[6]={},channel=0,security=AP_UNSUPPORTED;
  int8_t rssi=0;
};
struct NetworkState {
  char ssid[33]={};
  uint8_t bssid[6]={};
  uint32_t ip=0,mask=0,gateway=0,epoch=0,probes=0,replies=0,failures=0;
  uint16_t tested=0,total=0,hosts=0;
  uint32_t request=0;
  uint8_t channel=0,prefix=0,phase=NET_WAIT,error=NET_OK,apCount=0;
  bool enabled=true,connected=false,busy=false,limited=false;
  bool manual=false,scanPaused=false,apLimited=false,savedAutomatic=false;
  AccessPoint aps[AP_LIMIT];
  CameraState camera;
  CameraMarks cameraMarks;
  uint32_t cameraDiscoveryPasses=0,cameraChecks=0,cameraSuccesses=0;
  uint8_t cameraCandidates=0,cameraNamed=0,cameraProfiles=0;
  portScan::Status portScan;
  portScan::Inventory portInventory;
};
using HostCallback=void (*)(const uint8_t *bssid,uint32_t scan,uint32_t ip,uint32_t epoch,
                            const uint8_t *mac,uint16_t latency,uint8_t method);
using HostNameCallback=void (*)(uint32_t ip,uint32_t epoch,const char *name);
using HostScanCallback=void (*)(const uint8_t *bssid,uint32_t scan);
using PortScanTargetCallback=bool (*)(const portScan::Target &target);
bool networkBegin(HostCallback callback,HostNameCallback nameCallback,HostScanCallback scanCallback,
                  PortScanTargetCallback portScanTargetCallback);
void networkResolveHost(uint32_t ip,uint32_t epoch,uint32_t now,bool macChanged);
void networkNoteCameraHostname(uint32_t ip,uint32_t epoch,const char *name,uint32_t now);
bool networkNeedsRadio(uint32_t now,bool allowed,bool immediate);
void networkTick(uint32_t now,bool allowed,bool immediate,bool held,bool reserved);
const NetworkState &networkState();
void networkEnable(bool enable);
void networkRescan();
void networkTrack(uint32_t ip,uint32_t epoch=0);
void networkClearCameraMarks();
uint32_t networkPickAP(const uint8_t *bssid=nullptr);
uint32_t networkJoinAP(const AccessPoint &ap,const char *passkey,bool scanLan=true);
uint32_t networkCancelJoin();
uint32_t networkLeave();
void networkPauseScan(bool pause);
uint32_t networkStartPortScan(const portScan::Target &target,bool full,const char *label);
uint32_t networkStartPortInventory(const portScan::Target &lan,const char *label);
void networkStopPortScan(uint32_t id,bool discard);
void networkPortScanPage(uint32_t id,uint32_t page);
void networkHoldPortScanLink(bool hold);
bool networkPortScanHoldingLink();
