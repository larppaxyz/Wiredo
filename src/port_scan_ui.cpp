#include "port_scan_ui.h"
#include "mac_vendor.h"
#include "sd_storage.h"
#include "ui_theme.h"

#include <algorithm>

namespace {

enum class Screen { Off, Hosts, Results, Inventory };
enum class Connection { Idle, Finding, Joining, Verifying };
struct Button {
  int x,y,w,h;
  bool hit(int px,int py) const { return px>=x && px<x+w && py>=y && py<y+h; }
  void draw(const char *label,int color=CYAN,bool active=false) const { button(x,y,w,h,label,active,color); }
};

constexpr Button BACK{245,4,65,30}, QUICK{10,215,65,23}, FULL{81,215,65,23}, STOP{10,215,136,23};
constexpr Button PREV{218,215,40,23}, NEXT{269,215,41,23};
constexpr Button WLAN{10,215,136,23};
constexpr int HOST_ROWS=5,HOST_TOP=65,HOST_HEIGHT=28,RESULT_TOP=110,RESULT_HEIGHT=17;
Screen screen=Screen::Off;
Connection connection=Connection::Idle;
bool fromPicker=false,queuedFull=false,needsLogin=false,inventoryMode=false;
portScan::Target selected;
char selectedName[33]={};
uint32_t operation=0,hostPage=0,joinRequest=0,connectionAt=0;
const char *connectionMessage=nullptr;
Contact drawnHosts[HOST_ROWS];
uint8_t drawnCount=0;
uint32_t hostPages=1;

portScan::Target targetFor(const Contact &contact) {
  portScan::Target target;
  target.ip=contact.ip;target.epoch=contact.networkEpoch;
  memcpy(target.bssid,contact.lanBssid,sizeof(target.bssid));
  return target;
}

bool available(const NetworkState &network,const portScan::Target &target) {
  return network.connected && portScan::onSession(target,network.epoch,network.bssid);
}

bool onSelectedWlan(const NetworkState &net) {
  return net.connected && !memcmp(net.bssid,selected.bssid,sizeof(selected.bssid));
}

const Contact *currentHost(const RadioSnapshot &state) {
  if(!onSelectedWlan(state.network)) return nullptr;
  for(int i=0;i<state.count;++i) {
    const Contact &contact=state.contacts[i];
    if(contact.radio==2 && contact.ip==selected.ip && contact.networkEpoch==state.network.epoch &&
      !memcmp(contact.lanBssid,selected.bssid,sizeof(selected.bssid))) return &contact;
  }
  return nullptr;
}

void selectHost(const Contact &contact) {
  selected=targetFor(contact);
  memcpy(selectedName,contact.name,sizeof(selectedName));
  screen=inventoryMode?Screen::Inventory:Screen::Results;
}

void releaseJoin() {
  if(joinRequest) networkLeave();
  joinRequest=0;
  connection=Connection::Idle;
}

void connectionFailed(const char *message,bool login=false) {
  releaseJoin();
  connectionMessage=message;
  needsLogin=login;
}

void startOnHost(const Contact &contact) {
  selectHost(contact);
  connection=Connection::Idle;
  connectionMessage=nullptr;
  const String label=contact.name[0]?String(contact.name):hasHostMac(contact.mac)?macText(contact.mac):String();
  operation=networkStartPortScan(selected,queuedFull,label.c_str());
}

bool startOnLan(const NetworkState &net) {
  if(!onSelectedWlan(net) || net.phase!=NET_ONLINE || !net.hosts || net.scanPaused) return false;
  selected.ip=0;selected.epoch=net.epoch;
  connection=Connection::Idle;connectionMessage=nullptr;
  operation=networkStartPortInventory(selected,net.ssid);
  return true;
}

void connectForScan(const RadioSnapshot &state,bool full,uint32_t now) {
  queuedFull=full;
  needsLogin=false;
  connectionMessage=nullptr;
  if(inventoryMode) {if(startOnLan(state.network)) return;}
  else if(const auto *host=currentHost(state)) {startOnHost(*host);return;}
  connectionAt=now;
  if(onSelectedWlan(state.network)) {
    connection=Connection::Verifying;
    if(state.network.scanPaused) networkPauseScan(false);
    if(state.network.phase!=NET_SCAN) networkRescan();
  } else {
    joinRequest=networkPickAP(selected.bssid);
    connection=Connection::Finding;
  }
}

const char *connectionLabel() {
  switch(connection) {
    case Connection::Finding: return "Finding this host's access point...";
    case Connection::Joining: return "Connecting to WLAN...";
    case Connection::Verifying: return inventoryMode?"Waiting for LAN discovery...":"Checking the host on this WLAN...";
    default: return connectionMessage;
  }
}

void paintNavigation(uint32_t page,uint32_t pages) {
  PREV.draw("<",page?CYAN:MUTED);
  NEXT.draw(">",page+1<pages?CYAN:MUTED);
}

void paintHosts(const RadioSnapshot &state,int tileTop) {
  if(tileTop==0) {
    uint8_t indices[CONTACT_LIMIT],count=0;
    for(int i=0;i<state.count;++i) {
      const Contact &contact=state.contacts[i];
      if(contact.radio==2) indices[count++]=i;
    }
    std::sort(indices,indices+count,[&](uint8_t a,uint8_t b){
      const auto &left=state.contacts[a],&right=state.contacts[b];
      const bool leftLive=available(state.network,targetFor(left)),rightLive=available(state.network,targetFor(right));
      if(leftLive!=rightLive) return leftLive;
      if(left.ip!=right.ip) return left.ip<right.ip;
      return memcmp(left.lanBssid,right.lanBssid,sizeof(left.lanBssid))<0;
    });
    hostPages=std::max(1,(count+HOST_ROWS-1)/HOST_ROWS);
    hostPage=std::min(hostPage,hostPages-1);
    drawnCount=std::min<int>(HOST_ROWS,count-hostPage*HOST_ROWS);
    for(int row=0;row<drawnCount;++row) drawnHosts[row]=state.contacts[indices[hostPage*HOST_ROWS+row]];
  }
  text(inventoryMode?"SELECT A HOST'S WLAN":"SELECT A LAN HOST",12,40,2,CYAN);
  if(!drawnCount) {
    text(state.network.connected?"Waiting for discovered hosts":"Connect to WLAN to find hosts",12,89,2,AMBER);
    if(!state.network.connected) WLAN.draw("WLAN",AMBER);
  }
  for(int i=0;i<drawnCount;++i) {
    int y=HOST_TOP+i*HOST_HEIGHT;
    const Contact &contact=drawnHosts[i];
    canvas.drawRoundRect(10,y,300,HOST_HEIGHT-2,3,GRID);
    text(ipText(contact.ip),17,y+5,2,ICE);
    if(available(state.network,targetFor(contact))) text(fit(contact.name,146,1),155,y+9,1,MUTED);
    else {
      text(fit(contact.name,76,1),155,y+9,1,MUTED);
      text("CACHED",253,y+9,1,AMBER);
    }
  }
  if(hostPages>1) text(String(hostPage+1)+" / "+String(hostPages),12,223,1,MUTED);
  paintNavigation(hostPage,hostPages);
}

const char *phaseLabel(portScan::Phase phase) {
  using portScan::Phase;
  switch(phase) {
    case Phase::Running: return "SCANNING";
    case Phase::Complete: return "COMPLETE";
    case Phase::Stopped: return "STOPPED";
    case Phase::LinkLost: return "CONNECTION LOST";
    case Phase::Unavailable: return "REDISCOVER HOST";
    case Phase::ResourceError: return "RESOURCE LIMIT";
    default: return "READY";
  }
}

const portScan::Status *result(const RadioSnapshot &state) {
  return operation && state.network.portScan.id==operation?&state.network.portScan:nullptr;
}

const portScan::Inventory *inventoryResult(const RadioSnapshot &state) {
  return operation && state.network.portInventory.id==operation?&state.network.portInventory:nullptr;
}

bool running(const portScan::Status *scan) {
  return operation && (!scan || scan->phase==portScan::Phase::Running);
}

void paintArchive(uint32_t id,int y) {
  if(!id) return;
  switch(sdPortLogStatus(id)) {
    case PortLogStatus::Writing:text("SD: SAVING",12,y,1,CYAN);break;
    case PortLogStatus::Saved: {
      char name[SD_PORT_NAME_SIZE];sdPortLogName(id,name);
      text(name[0]?name:"SD: SAVED",12,y,1,GREEN);break;
    }
    case PortLogStatus::Error:text("SD: LOG INCOMPLETE",12,y,1,AMBER);break;
    default:text("SD: CARD UNAVAILABLE",12,y,1,MUTED);break;
  }
}

void paintResult(const portScan::Match &match,int y) {
  using portScan::Service;
  canvas.drawFastHLine(12,y-2,296,GRID);
  text(String(match.port),12,y,2,ICE);
  text(portScan::serviceName(match.service),62,y+4,1,match.service==Service::Open?MUTED:GREEN);
  if(match.service==Service::Http || match.service==Service::Tls) {
    const char *scheme=match.service==Service::Tls?"https://":"http://";
    if(match.service==Service::Tls) text("HTTPS?",92,y+4,1,AMBER);
    text(String(scheme)+ipText(selected.ip)+":"+String(match.port)+"/",133,y+4,1,CYAN);
  } else if(match.service==Service::Open) {
    if(const char *hint=portScan::portHint(match.port)) text(String("Typical: ")+hint,133,y+4,1,MUTED);
  }
}

void paintResults(const RadioSnapshot &state) {
  const auto *scan=result(state);
  const bool active=running(scan),ready=currentHost(state),connecting=connection!=Connection::Idle;
  text(ipText(selected.ip),12,39,2,ICE);
  text(fit(selectedName,152,1),152,43,1,MUTED);
  if(scan) {
    text(phaseLabel(scan->phase),12,64,1,active?CYAN:scan->phase==portScan::Phase::Complete?GREEN:AMBER);
    text(String(scan->tested)+" / "+String(scan->total),126,64,1,MUTED);
    text(String(scan->open)+" OPEN",222,64,1,ICE);
    canvas.drawRect(12,80,296,6,GRID);
    if(scan->total && scan->tested) canvas.fillRect(13,81,294*scan->tested/scan->total,4,active?CYAN:GREEN);
    for(uint8_t row=0;row<scan->page.count;++row) paintResult(scan->page.rows[row],RESULT_TOP+row*RESULT_HEIGHT);
    if(!active && scan->tested && !scan->open) text("No open ports found in this scan",12,115,2,MUTED);
    if(scan->detailLimit) text("DETAIL LIMIT",224,94,1,AMBER);
    paintArchive(operation,199);
    if(scan->open>portScan::ROWS) {
      uint32_t pages=(scan->open+portScan::ROWS-1)/portScan::ROWS;
      text(String(scan->page.index+1)+" / "+String(pages),152,223,1,MUTED);
      paintNavigation(scan->page.index,pages);
    }
  } else if(active) {
    text("STARTING",12,64,1,CYAN);
  } else if(ready && !connecting && !connectionMessage) {
    text("Quick checks common ports",12,87,2,MUTED);
    text("Full checks all 65,535 TCP ports",12,109,2,MUTED);
  }
  if(!active) {
    if(const char *label=connectionLabel()) text(label,12,94,1,connecting?CYAN:AMBER);
    else if(!ready) text("Quick or Full connects to this WLAN",12,94,1,AMBER);
    if(needsLogin) text("Choose WLAN LOGIN to enter the Wi-Fi key",12,105,1,MUTED);
  }
  if(active) STOP.draw("STOP",AMBER,true);
  else if(connecting) STOP.draw("CANCEL",AMBER,true);
  else if(needsLogin) WLAN.draw("WLAN LOGIN",AMBER);
  else {QUICK.draw("QUICK",GREEN);FULL.draw("FULL");}
}

void paintInventory(const RadioSnapshot &state) {
  const auto &net=state.network;
  const auto *inventory=inventoryResult(state);
  const bool active=operation && (!inventory || inventory->phase==portScan::Phase::Running);
  const bool connecting=connection!=Connection::Idle;
  if(onSelectedWlan(net)) text(fit(net.ssid,296),12,39,2,ICE);
  else text(macText(selected.bssid),12,39,2,MUTED);
  if(inventory) {
    text(phaseLabel(inventory->phase),12,64,1,active?CYAN:inventory->phase==portScan::Phase::Complete?GREEN:AMBER);
    text(String(inventory->finished)+" / "+String(inventory->total)+" HOSTS",125,64,1,MUTED);
    text(String(inventory->open)+" OPEN",222,64,1,ICE);
    canvas.drawRect(12,80,296,6,GRID);
    if(inventory->total && inventory->finished)
      canvas.fillRect(13,81,294*inventory->finished/inventory->total,4,active?CYAN:GREEN);
    if(inventory->currentIp) text("Checking "+ipText(inventory->currentIp),12,94,1,CYAN);
    for(uint8_t i=0;i<inventory->count;++i) {
      const auto &finding=inventory->recent[i];
      const int y=RESULT_TOP+i*RESULT_HEIGHT;
      canvas.drawFastHLine(12,y-2,296,GRID);
      text(ipText(finding.ip),12,y,2,ICE);
      text(String(finding.match.port),143,y,2,ICE);
      text(portScan::serviceName(finding.match.service),197,y+4,1,
        finding.match.service==portScan::Service::Open?MUTED:GREEN);
    }
    paintArchive(operation,199);
  } else if(active) text("STARTING",12,64,1,CYAN);
  else if(!connecting && !connectionMessage) {
    text("Quick checks on discovered hosts",12,76,2,MUTED);
    text("Open ports are saved to the SD card",12,100,2,MUTED);
  }
  if(!active) if(const char *label=connectionLabel()) text(label,12,94,1,connecting?CYAN:AMBER);
  if(active) STOP.draw("STOP",AMBER,true);
  else if(connecting) STOP.draw("CANCEL",AMBER,true);
  else if(needsLogin) WLAN.draw("WLAN LOGIN",AMBER);
  else STOP.draw("START",GREEN);
}

} // namespace

bool portScanVisible() { return screen!=Screen::Off; }

void portScanOpen(const Contact *host) {
  portScanClose();
  networkHoldPortScanLink(true);
  hostPage=0;hostPages=1;drawnCount=0;
  fromPicker=!host;
  if(host) selectHost(*host);
  else screen=Screen::Hosts;
}

void portScanOpenInventory(const RadioSnapshot &state) {
  portScanOpen();
  inventoryMode=true;
  if(state.network.connected) {
    selected={};selected.epoch=state.network.epoch;
    memcpy(selected.bssid,state.network.bssid,sizeof(selected.bssid));
    screen=Screen::Inventory;fromPicker=false;
  }
}

void portScanClose() {
  if(operation) networkStopPortScan(operation,true);
  releaseJoin();
  networkHoldPortScanLink(false);
  connectionMessage=nullptr;needsLogin=false;
  inventoryMode=false;
  operation=0;
  screen=Screen::Off;
}

void portScanUpdate(const RadioSnapshot &state,uint32_t now) {
  if(screen!=Screen::Results && screen!=Screen::Inventory) return;
  if(connection==Connection::Idle) {
    if(needsLogin && (inventoryMode?onSelectedWlan(state.network):currentHost(state)!=nullptr)) {
      needsLogin=false;connectionMessage=nullptr;
    }
    return;
  }
  const auto &net=state.network;
  if(joinRequest && net.request==joinRequest && net.phase==NET_FAILED) {
    const bool authFailed=net.error==NET_AUTH_ERROR;
    connectionFailed(authFailed?"Saved WLAN login was rejected":"Could not connect to this WLAN",authFailed);
    return;
  }
  if(connection==Connection::Verifying) {
    if(!onSelectedWlan(net)) connectionFailed("WLAN connection lost");
    else {
      // Let LAN discovery finish its ARP and ICMP work before opening TCP probes.
      if(net.phase==NET_ONLINE) {
        if(inventoryMode) {if(startOnLan(net)) return;}
        else if(const auto *host=currentHost(state)) {startOnHost(*host);return;}
      }
      if(now-connectionAt>=30000)
        connectionFailed(inventoryMode?"No discovered hosts on this WLAN":"This device did not reply on the WLAN");
    }
    return;
  }
  if(now-connectionAt>=(connection==Connection::Finding?18000u:30000u)) {
    connectionFailed("WLAN connection timed out");
    return;
  }
  if(net.request!=joinRequest) return;
  if(connection==Connection::Joining) {
    if(onSelectedWlan(net)) {
      connection=Connection::Verifying;connectionAt=now;
    }
    return;
  }
  if(net.phase!=NET_AP_LIST) return;
  const AccessPoint *ap=nullptr;
  for(int i=0;i<net.apCount;++i) if(!memcmp(net.aps[i].bssid,selected.bssid,sizeof(selected.bssid))) {
    ap=&net.aps[i];break;
  }
  if(!ap) {connectionFailed("This host's access point is out of range");return;}
  char passkey[WLAN_PASSKEY_MAX+1]={};
  AccessPoint pinned=*ap;
  const bool wpa2=ap->security==AP_WPA2 || ap->security==AP_WPA_WPA2 || ap->security==AP_WPA2_WPA3;
  const bool saved=wpa2 && sdLookupLogin(ap->bssid,passkey) && wlanPasskeyValid(passkey);
  if(saved) pinned.security=AP_WPA2;
  const uint32_t join=ap->security==AP_OPEN || saved?networkJoinAP(pinned,passkey):0;
  erasePasskey(passkey,sizeof(passkey));
  if(!join) {connectionFailed("WLAN login needed for this access point",true);return;}
  joinRequest=join;connection=Connection::Joining;connectionAt=now;
}

void portScanPaint(const RadioSnapshot &state,int tileTop) {
  clearScene();
  text(inventoryMode?"LAN INVENTORY":"PORT SCAN",10,3,4,ICE);
  BACK.draw("BACK");
  if(screen==Screen::Hosts) paintHosts(state,tileTop);
  else if(inventoryMode) paintInventory(state);
  else paintResults(state);
  presentTile();
}

bool portScanTap(const RadioSnapshot &state,int x,int y,uint8_t (&wlanBssid)[6]) {
  if(BACK.hit(x,y)) {
    const bool returnToPicker=fromPicker && screen!=Screen::Hosts;
    const bool pickerInventory=inventoryMode;
    portScanClose();
    if(returnToPicker) {screen=Screen::Hosts;inventoryMode=pickerInventory;networkHoldPortScanLink(true);}
    return false;
  }
  if(screen==Screen::Hosts) {
    if(PREV.hit(x,y) && hostPage) --hostPage;
    else if(NEXT.hit(x,y) && hostPage+1<hostPages) ++hostPage;
    else if(x>=10 && x<310 && y>=HOST_TOP && y<HOST_TOP+drawnCount*HOST_HEIGHT)
      selectHost(drawnHosts[(y-HOST_TOP)/HOST_HEIGHT]);
    else if(!drawnCount && !state.network.connected && WLAN.hit(x,y)) {portScanClose();return true;}
    return false;
  }
  const auto *inventory=inventoryResult(state);
  const auto *scan=result(state);
  const bool active=inventoryMode?operation && (!inventory || inventory->phase==portScan::Phase::Running):running(scan);
  if(active) {
    if(STOP.hit(x,y)) networkStopPortScan(operation,false);
  } else if(connection!=Connection::Idle) {
    if(STOP.hit(x,y)) {releaseJoin();connectionMessage="Connection check canceled";}
  } else if(needsLogin) {
    if(WLAN.hit(x,y)) {memcpy(wlanBssid,selected.bssid,sizeof(wlanBssid));portScanClose();return true;}
  } else if(inventoryMode?STOP.hit(x,y):(QUICK.hit(x,y) || FULL.hit(x,y))) {
    connectForScan(state,!inventoryMode && FULL.hit(x,y),millis());
  }
  if(!inventoryMode && scan && PREV.hit(x,y) && scan->page.index) networkPortScanPage(operation,scan->page.index-1);
  if(!inventoryMode && scan && NEXT.hit(x,y) && (scan->page.index+1)*portScan::ROWS<scan->open)
    networkPortScanPage(operation,scan->page.index+1);
  return false;
}
