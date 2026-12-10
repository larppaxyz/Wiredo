#include "lan_ui.h"
#include "port_scan_ui.h"
#include "camera_preview.h"
#include "mac_vendor.h"
#include "sd_storage.h"
#include "ui_theme.h"
#include "wlan_passkey.h"
#include <algorithm>

namespace {
enum class Screen { OFF,PICKER,KEY,CONNECT,LAN,CAMERAS,CAMERA_URL,CAMERA_PRESETS,CAMERA_PREVIEW };
Screen screen=Screen::OFF;
uint32_t request=0;
AccessPoint chosen;
char passkey[WLAN_PASSKEY_MAX+1]={};
size_t keyLength=0;
bool reveal=false,invalidKey=false,listView=false,unsupported=false;
int keyboard=0,apPage=0,hostPage=0;
constexpr int AP_ROWS=5,LIST_ROWS=4,MAP_NODES=10;
constexpr uint32_t HOST_LIFETIME=150000;
uint32_t drawnIPs[MAP_NODES]={},drawnGateway=0,drawnEpoch=0;
int drawnPages=1,drawnCount=0;
uint32_t cameraEpoch=0,cameraOperation=0;
char snapshotUrl[CAMERA_URL_LIMIT+1]={};
size_t urlLength=0;
int urlKeyboard=0;
int cameraPage=0,cameraPages=1,paintedCameraCount=0;
uint32_t paintedCameraIPs[8]={};
SdArchive previewArchive=SD_ARCHIVE_NONE;
CameraUrl selectedCamera;
uint32_t selectedCameraIp=0;
CameraImage *cameraFrame=nullptr;
bool invalidUrl=false,framePainted=false,decodeFailed=false;
bool presetNeedsAddress=false;
struct CameraPreset {const char *label,*path;};
constexpr CameraPreset CAMERA_PRESETS[]={
  {"Axis VAPIX","/axis-cgi/jpg/image.cgi?resolution=320x240&compression=50"},
  {"Hikvision ISAPI","/ISAPI/Streaming/channels/1/picture"},
  {"Frigate NVR","/api/camera_name/latest.jpg?height=240"},
};

const char *const keyRows[4][3]={
  {"qwertyuiop","asdfghjkl","zxcvbnm"},
  {"QWERTYUIOP","ASDFGHJKL","ZXCVBNM"},
  {"1234567890","@#$%&*-_+","!?.,:/="},
  {"~`^|\\()[]","{}<>'\";",""}
};
struct Area {
  int x,y,w,h;
  bool contains(int px,int py) const {return px>=x && px<x+w && py>=y && py<y+h;}
  void draw(const char *label,bool active=false,int color=CYAN) const {button(x,y,w,h,label,active,color);}
};
constexpr Area BACK{245,4,65,30},PREVIOUS_AP{10,207,38,29},NEXT_AP{53,207,38,29},
  REFRESH{99,207,99,29},AUTO_JOIN{205,207,105,29};
constexpr Area REVEAL{245,59,65,29},CANCEL_KEY{10,207,140,29},CONNECT{168,207,142,29};
constexpr Area KEYS[6]={{10,173,39,28},{52,173,39,28},{94,173,39,28},{136,173,39,28},
  {178,173,68,28},{249,173,61,28}};
constexpr Area CANCEL_LINK{10,207,140,29},RETRY{168,207,142,29};
constexpr Area CAM_REFRESH{10,207,92,29},CAM_URL{109,207,93,29},
  CAM_PREVIOUS{209,207,46,29},CAM_NEXT{263,207,47,29};
constexpr Area CAM_PRESETS{238,37,72,21};
constexpr Area PREVIOUS_HOST{10,179,39,24},NEXT_HOST{54,179,39,24},
  SCAN{10,207,58,29},RESCAN{73,207,69,29},VIEW{147,207,59,29},DISCONNECT{211,207,99,29};
constexpr Area INVENTORY{211,54,99,19};
constexpr int GATEWAY_X=160,GATEWAY_Y=132;

void wipeEntry() {
  erasePasskey(passkey,sizeof(passkey));
  keyLength=0;reveal=false;invalidKey=false;keyboard=0;
}
void title(const char *label,const char *back=nullptr) {
  text(label,10,3,4,ICE);
  canvas.drawFastHLine(10,36,300,GRID);
  if(back) BACK.draw(back);
}
String displaySSID(const char *ssid,int width,int font=2) {
  char printable[33]={};
  for(size_t i=0;i<32 && ssid[i];++i) {
    uint8_t c=ssid[i];
    printable[i]=c>=32 && c<=126?c:'?';
  }
  return fit(printable,width,font);
}
const char *securityLabel(uint8_t security) {
  switch(security) {
    case AP_OPEN:return "OPEN";
    case AP_WPA:return "WPA";
    case AP_WPA2:return "WPA2";
    case AP_WPA_WPA2:return "WPA/WPA2";
    case AP_WPA3:return "WPA3";
    case AP_WPA2_WPA3:return "WPA2/WPA3";
    default:return "OTHER";
  }
}
const char *errorLabel(uint8_t error) {
  switch(error) {
    case NET_AP_SCAN_ERROR:return "AP scan failed";
    case NET_AUTH_ERROR:return "Authentication failed";
    case NET_AP_MISSING:return "Access point unavailable";
    case NET_ASSOC_ERROR:return "Could not associate";
    case NET_DHCP_TIMEOUT:return "DHCP timed out";
    case NET_LINK_LOST:return "Wi-Fi link lost";
    case NET_DISCOVERY_ERROR:return "Could not start LAN discovery";
    default:return "Preparing Wi-Fi";
  }
}
Area apRow(int row) {return {10,54+row*30,300,28};}
Area keyArea(int row,int col) {return {10+30*col,92+27*row,28,25};}
Area hostRow(int row) {return {10,76+25*row,300,23};}
Area cameraRow(int index) {return {10+(index%2)*152,65+(index/2)*34,148,30};}
Area presetRow(int index) {return {10,56+index*40,300,35};}
bool current(const NetworkState &net) {return net.manual && net.request==request;}
bool failed(const NetworkState &net) {return current(net) && net.phase==NET_FAILED;}
int pages(int count,int pageSize) {return std::max(1,(count+pageSize-1)/pageSize);}
bool cameraScreen() {return screen==Screen::CAMERAS || screen==Screen::CAMERA_URL ||
  screen==Screen::CAMERA_PRESETS || screen==Screen::CAMERA_PREVIEW;}

void paintKeyboard(int layout,bool spaces) {
  for(int row=0;row<3;++row) for(int col=0;keyRows[layout][row][col];++col) {
    char label[]={keyRows[layout][row][col],0};
    keyArea(row,col).draw(label);
  }
  const char *labels[]={"abc","ABC","123","#+=","SPACE","DEL"};
  for(int i=0;i<6;++i) if(i!=4 || spaces) KEYS[i].draw(labels[i],i==layout);
}
bool editKeyboard(int x,int y,int &layout,char *value,size_t &length,size_t limit,bool spaces) {
  char letter=0;
  for(int i=0;i<6;++i) if(KEYS[i].contains(x,y)) {
    if(i<4) {layout=i;return true;}
    if(i==5) {if(length) value[--length]=0;return true;}
    if(spaces) letter=' ';
    break;
  }
  for(int row=0;row<3;++row) for(int col=0;keyRows[layout][row][col];++col)
    if(keyArea(row,col).contains(x,y)) letter=keyRows[layout][row][col];
  if(!letter || length==limit) return false;
  value[length++]=letter;value[length]=0;
  return true;
}

void paintPicker(const NetworkState &net) {
  title("WLAN / APs","BACK");
  bool ready=current(net) && net.phase!=NET_PICKING;
  int count=ready?net.apCount:0;
  int totalPages=pages(count,AP_ROWS);
  apPage=std::min(apPage,totalPages-1);
  text(!ready?"SCANNING 2.4 GHz":unsupported?"CHOOSE OPEN OR PERSONAL WI-FI":
    failed(net)?"REFRESH TO RETRY":String(count)+(net.apLimited?"+":"")+" APs / "+String(apPage+1)+"/"+String(totalPages),
    12,42,1,unsupported?AMBER:CYAN);
  for(int row=0;row<AP_ROWS;++row) {
    int index=apPage*AP_ROWS+row;
    if(index>=count) break;
    const AccessPoint &ap=net.aps[index];
    Area item=apRow(row);
    gradientRect(item.x,item.y,item.w,item.h,PANEL,BG);
    canvas.fillRect(10,item.y+3,2,22,ap.security==AP_UNSUPPORTED?MUTED:ap.security==AP_OPEN?GREEN:CYAN);
    text(displaySSID(ap.ssid,215),17,item.y,2,ICE);
    text(String(ap.rssi)+" dBm",248,item.y,2,MUTED);
    text(macText(ap.bssid),17,item.y+17,1,MUTED);
    text(String(securityLabel(ap.security))+" / CH "+String(ap.channel),202,item.y+17,1,ap.security==AP_OPEN?GREEN:AMBER);
  }
  if(!count) {
    text(!ready?"Listening for access points":failed(net)?errorLabel(net.error):"No named APs found",17,102,2,failed(net)?AMBER:MUTED);
    if(ready && !failed(net)) text("Tap REFRESH to scan again",17,125,1,MUTED);
  }
  PREVIOUS_AP.draw("<");NEXT_AP.draw(">");REFRESH.draw("REFRESH");
  AUTO_JOIN.draw(net.enabled?"AUTO ON":"AUTO OFF",net.enabled,AMBER);
}

void paintPasskey() {
  title(chosen.security==AP_OPEN?"WLAN / JOIN":"WLAN / PASSKEY");
  text(displaySSID(chosen.ssid,185),12,39,2,ICE);
  text(macText(chosen.bssid),207,44,1,MUTED);
  if(chosen.security==AP_OPEN) {
    text(String(securityLabel(chosen.security))+" / CH "+String(chosen.channel),12,63,1,MUTED);
    text("Connect and scan this local subnet?",12,101,2,AMBER);
  } else {
    gradientRect(10,59,229,29,PANEL,DARK);
    canvas.drawRect(10,59,229,29,invalidKey?RED:GRID);
    REVEAL.draw(reveal?"HIDE":"SHOW",reveal,AMBER);
    if(!keyLength) text("Enter passkey",17,67,2,MUTED);
    size_t first=keyLength>34?keyLength-34:0;
    for(size_t i=first;i<keyLength;++i)
      canvas.drawChar(17+(i-first)*6,70,reveal?passkey[i]:'*',ICE,0x0422,1);
    paintKeyboard(keyboard,true);
    if(invalidKey) text("Use 8-63 chars or a 64-digit hex key",12,148,1,RED);
    else if(keyboard==3) text(String(keyLength)+" / 64",17,148,1,MUTED);
  }
  CANCEL_KEY.draw("CANCEL");CONNECT.draw("CONNECT",true,GREEN);
}

void paintConnect(const NetworkState &net,uint32_t now) {
  bool error=failed(net);
  bool dhcp=current(net) && net.phase==NET_DHCP;
  title("WLAN / LINK");
  text(displaySSID(chosen.ssid,296,4),12,49,4,ICE);
  text(macText(chosen.bssid)+" / CH "+String(chosen.channel),13,77,1,MUTED);
  int tint=error?RED:dhcp?GREEN:CYAN;
  text(error?errorLabel(net.error):dhcp?"Getting IP":"Connecting",12,103,2,tint);
  gradientRect(12,130,296,4,GRID,DARK);
  if(!error) {
    int start=12+(now/9)%257;
    for(int i=0;i<39;++i) canvas.drawFastVLine(start+i,130,4,blend(GRID,tint,i/38.0f));
    text("1  ASSOCIATE",12,148,1,dhcp?GREEN:CYAN);
    text("2  DHCP",125,148,1,dhcp?CYAN:MUTED);
    text("3  CONNECTED",229,148,1,MUTED);
  } else {
    const char *hint=net.error==NET_AUTH_ERROR?"Check the passkey and try again":
      net.error==NET_DHCP_TIMEOUT?"Associated / no IPv4 lease":
      net.error==NET_AP_MISSING?"Refresh the AP list if it changed channel":"Choose Retry or return to the AP list";
    text(hint,12,145,1,MUTED);
  }
  CANCEL_LINK.draw(error?"AP LIST":"CANCEL");
  if(error) RETRY.draw("RETRY",true,AMBER);
}

struct Hosts {
  const Contact *rows[CONTACT_LIMIT];
  int count=0;
  const Contact *gateway=nullptr;
};
Hosts hostsOnLAN(const RadioSnapshot &state,uint32_t now) {
  Hosts result;
  if(!current(state.network) || !state.network.connected) return result;
  for(int i=0;i<state.count;++i) {
    const Contact &c=state.contacts[i];
    if(c.radio!=2 || c.networkEpoch!=state.network.epoch || now-c.lastSeen>=HOST_LIFETIME) continue;
    if(c.ip==state.network.gateway) result.gateway=&c;
    if(listView || c.ip!=state.network.gateway) result.rows[result.count++]=&c;
  }
  std::sort(result.rows,result.rows+result.count,[](const Contact *a,const Contact *b){return a->ip<b->ip;});
  return result;
}
const Contact *drawnHost(const RadioSnapshot &state,uint32_t ip,uint32_t now) {
  if(!ip || !current(state.network) || !state.network.connected || drawnEpoch!=state.network.epoch) return nullptr;
  for(int i=0;i<state.count;++i) {
    const Contact &c=state.contacts[i];
    if(c.radio==2 && c.ip==ip && c.networkEpoch==drawnEpoch && now-c.lastSeen<HOST_LIFETIME) return &c;
  }
  return nullptr;
}
void mapPoint(int row,int &x,int &y) {
  x=34+63*(row%5);y=row<5?91:164;
}
uint16_t hostTint(const Contact &c,uint32_t now) {
  return blend(BG,AMBER,1.0f-0.8f*float(now-c.lastSeen)/HOST_LIFETIME);
}
void replyPulse(const Contact &c,int x,int y,uint32_t now) {
  uint32_t age=now-c.lastSeen;
  if(age<1000) canvas.drawCircle(x,y,6+age/100,blend(BG,AMBER,1-age/1000.0f));
}
void paintMap(const NetworkState &net,const Hosts &hosts,uint32_t now,int start) {
  gradientRect(10,76,300,100,0x0844,DARK);
  for(int x=10;x<310;x+=15) canvas.drawFastVLine(x,76,100,TRAIL);
  for(int y=76;y<176;y+=14) canvas.drawFastHLine(10,y,300,TRAIL);
  for(int i=start;i<hosts.count && i<start+MAP_NODES;++i) {
    int x,y;mapPoint(i-start,x,y);
    const Contact &c=*hosts.rows[i];
    uint16_t tint=hostTint(c,now);
    canvas.drawLine(GATEWAY_X,GATEWAY_Y,x,y,blend(GRID,tint,0.2f));
    replyPulse(c,x,y,now);
    const CameraMark *mark=net.cameraMarks.find(net.bssid,c.ip,now);
    if(mark) cameraGlyph(x,y,mark->retrieved,mark->retrieved?GREEN:AMBER);
    else canvas.fillCircle(x,y,4,tint);
    canvas.setTextColor(tint);
    const char *vendor=macVendor(c.mac);
    String label=c.name[0]?String(c.name):vendor?String(vendor):String((c.ip>>8)&255)+"."+String(c.ip&255);
    if(c.name[0]) {
      int dot=label.indexOf('.');
      if(dot>0) label.remove(dot);
    }
    canvas.drawCentreString(fit(label.c_str(),54,1),x,y+(y<GATEWAY_Y?7:-15),1);
  }
  canvas.fillRoundRect(113,119,94,26,4,PANEL);
  canvas.drawRoundRect(113,119,94,26,4,hosts.gateway?hostTint(*hosts.gateway,now):uint16_t(GRID));
  if(net.gateway) {
    text("GATEWAY",118,121,1,hosts.gateway?AMBER:MUTED);
    text(ipText(net.gateway),118,133,1,ICE);
    if(hosts.gateway) replyPulse(*hosts.gateway,199,125,now);
  } else text("LAN",118,128,1,ICE);
}
void paintLAN(const RadioSnapshot &state,uint32_t now) {
  const NetworkState &net=state.network;
  title(listView?"LAN / HOSTS":"LAN / TOPOLOGY");
  BACK.draw("CAM");
  text(displaySSID(net.ssid,194),12,40,2,ICE);
  text(net.scanPaused?"PAUSED":net.phase==NET_SCAN?"SCANNING":"CONNECTED",244,45,1,net.scanPaused?AMBER:GREEN);
  text(ipText(net.ip)+"/"+String(net.prefix)+(net.limited?" /24 WINDOW":""),12,59,1,MUTED);
  INVENTORY.draw("SCAN ALL",false,CYAN);
  Hosts hosts=hostsOnLAN(state,now);
  int pageSize=listView?LIST_ROWS:MAP_NODES;
  drawnPages=pages(hosts.count,pageSize);
  hostPage=std::min(hostPage,drawnPages-1);
  int start=hostPage*pageSize;
  drawnCount=std::min(pageSize,hosts.count-start);
  drawnGateway=hosts.gateway?hosts.gateway->ip:0;
  drawnEpoch=net.epoch;
  for(int i=0;i<drawnCount;++i) drawnIPs[i]=hosts.rows[start+i]->ip;
  if(listView) {
    for(int row=0;row<LIST_ROWS && hostPage*pageSize+row<hosts.count;++row) {
      const Contact &c=*hosts.rows[hostPage*pageSize+row];
      Area item=hostRow(row);
      gradientRect(item.x,item.y,item.w,item.h,PANEL,BG);
      replyPulse(c,18,item.y+11,now);
      canvas.fillCircle(18,item.y+11,3,hostTint(c,now));
      const char *vendor=macVendor(c.mac);
      String identifier=c.name[0]?String(c.name):vendor?String(vendor):
        hasHostMac(c.mac)?macText(c.mac):String(c.ip==net.gateway?"Gateway":"Host");
      text(fit(identifier.c_str(),166,1),28,item.y+2,1,hostTint(c,now));
      text(ipText(c.ip),28,item.y+13,1,MUTED);
      text(c.ip==net.gateway?"GW":hostMethods(c.method),197,item.y+7,1,MUTED);
      text(c.method&HOST_PING?String(c.latency)+" ms":String("--"),267,item.y+7,1,MUTED);
    }
    if(!hosts.count) text("Waiting for local replies",12,109,2,MUTED);
  } else paintMap(net,hosts,now,hostPage*pageSize);
  PREVIOUS_HOST.draw("<");NEXT_HOST.draw(">");
  int seen=hosts.count+(!listView && hosts.gateway?1:0);
  text(String(hostPage+1)+"/"+String(drawnPages)+"  "+String(seen)+" SHOWN",100,182,1,MUTED);
  text(String(net.hosts)+" HOSTS / PASS",217,182,1,AMBER);
  text(String(net.tested)+"/"+String(net.total),100,194,1,MUTED);
  gradientRect(163,196,147,3,BG,GRID);
  if(net.total) canvas.fillRect(163,196,147*net.tested/net.total,3,net.scanPaused?MUTED:AMBER);
  SCAN.draw(net.scanPaused?"SCAN":"PAUSE",net.scanPaused,AMBER);
  RESCAN.draw("RESCAN");VIEW.draw(listView?"MAP":"LIST");DISCONNECT.draw("DISCONNECT");
}
void beginJoin() {
  request=networkJoinAP(chosen,passkey);
  wipeEntry();
  screen=Screen::CONNECT;
}
void clearFrame() {
  if(cameraFrame) cameraFrame->release();
  cameraFrame=nullptr;framePainted=decodeFailed=false;previewArchive=SD_ARCHIVE_NONE;
}
void closeCameras() {
  if(!cameraScreen()) return;
  clearFrame();
  erasePasskey(snapshotUrl,sizeof(snapshotUrl));
  urlLength=0;selectedCamera={};selectedCameraIp=0;
  cameraCancel(cameraEpoch);
  cameraEpoch=cameraOperation=0;
  screen=Screen::LAN;
}
void enterCameraUrl(uint32_t ip) {
  urlLength=snprintf(snapshotUrl,sizeof(snapshotUrl),"http://%s",ip?ipText(ip).c_str():"");
  urlKeyboard=2;invalidUrl=false;presetNeedsAddress=false;selectedCameraIp=0;
  screen=Screen::CAMERA_URL;
}
bool snapshotAddress(char (&address)[30],const NetworkState &net) {
  if(strncmp(snapshotUrl,"http://",7)) return false;
  const char *path=strchr(snapshotUrl+7,'/');
  size_t length=path?size_t(path-snapshotUrl):urlLength;
  if(length+2>sizeof(address)) return false;
  memcpy(address,snapshotUrl,length);
  address[length]='/';address[length+1]=0;
  CameraUrl parsed;
  if(!parseCameraUrl(address,parsed) || !cameraPeer(parsed.ip,net.ip,net.mask)) return false;
  address[length]=0;
  return true;
}
void fetchSnapshot() {
  clearFrame();
  cameraOperation=cameraFetch(cameraEpoch,selectedCamera,selectedCameraIp);
  screen=Screen::CAMERA_PREVIEW;
}
void selectCamera(uint32_t ip,const NetworkState &net) {
  enterCameraUrl(ip);
  SavedCamera profile;
  for(int i=0;ip && sdCameraProfile(net.bssid,i,profile);++i) {
    bool ready=profile.cameraIp==ip && cameraPeer(ip,net.ip,net.mask) && cameraPeer(profile.url.ip,net.ip,net.mask);
    if(ready) {
      String address=ipText(profile.url.ip);
      int length=profile.url.port==80?
        snprintf(snapshotUrl,sizeof(snapshotUrl),"http://%s%s",address.c_str(),profile.url.path):
        snprintf(snapshotUrl,sizeof(snapshotUrl),"http://%s:%u%s",address.c_str(),unsigned(profile.url.port),profile.url.path);
      if(length>0 && size_t(length)<sizeof(snapshotUrl)) {
        urlLength=length;selectedCamera=profile.url;selectedCameraIp=ip;
        fetchSnapshot();
      } else enterCameraUrl(ip);
    }
    erasePasskey(profile.url.path,sizeof(profile.url.path));
    if(ready) break;
  }
}
bool cameraVendorHint(const char *vendor) {
  if(!vendor) return false;
  const char *const names[]={"tapo","tp-link","hikvision","dahua","ezviz","hanwha","reolink","axis communications","vivotek","foscam","amcrest"};
  for(const auto *name:names) if(strcasestr(vendor,name)) return true;
  return false;
}
const char *cameraEvidence(uint8_t flags) {
  if((flags&(CAM_ONVIF|CAM_SSDP))==(CAM_ONVIF|CAM_SSDP)) return "ONVIF + SSDP";
  if(flags&CAM_ONVIF) return flags&CAM_CONFIGURED?"ONVIF / SAVED":"ONVIF video";
  if(flags&CAM_SSDP) return flags&CAM_CONFIGURED?"SSDP / SAVED":"UPnP camera";
  if(flags&CAM_CONFIGURED) return "Saved endpoint";
  if(flags&CAM_HOSTNAME) return "C200 hostname";
  if(flags&CAM_RTSP) return "RTSP service";
  return "Vendor hint";
}
void paintCameras(const RadioSnapshot &radio,uint32_t now) {
  const CameraState &cam=radio.network.camera;
  title("LAN / CAMERAS","BACK");
  bool waiting=cameraOperation && (cam.operation!=cameraOperation || cam.phase==CAM_DISCOVERING);
  bool error=!waiting && cameraOperation && cam.phase==CAM_ERROR;
  uint32_t ips[CAMERA_LIMIT+8];
  uint8_t flags[CAMERA_LIMIT+8];
  int count=0;
  if(cam.operation==cameraOperation || !cameraOperation) {
    for(int i=0;i<cam.count;++i) {ips[count]=cam.addresses[i];flags[count++]=cam.sources[i];}
    for(bool named:{true,false}) for(int i=0;!waiting && i<radio.count && count<cam.count+8;++i) {
      const Contact &host=radio.contacts[i];
      if(host.radio!=2 || host.networkEpoch!=radio.network.epoch || now-host.lastSeen>=HOST_LIFETIME) continue;
      if(named?!c200Hostname(host.name):!cameraVendorHint(macVendor(host.mac))) continue;
      if(std::find(ips,ips+count,host.ip)==ips+count) {ips[count]=host.ip;flags[count++]=named?CAM_HOSTNAME:0;}
    }
  }
  cameraPages=pages(count,8);
  cameraPage=std::min(cameraPage,cameraPages-1);
  paintedCameraCount=std::min(8,count-cameraPage*8);
  text(waiting?"ONVIF / SSDP / RTSP discovery":error?"Discovery unavailable":
    String(count)+" results  /  "+String(cameraPage+1)+" of "+String(cameraPages),12,43,2,error?AMBER:CYAN);
  for(int i=0;i<paintedCameraCount;++i) {
    int index=cameraPage*8+i;
    Area row=cameraRow(i);
    paintedCameraIPs[i]=ips[index];
    gradientRect(row.x,row.y,row.w,row.h,PANEL,DARK);
    text(ipText(ips[index]),row.x+5,row.y+1,2,ICE);
    text(cameraEvidence(flags[index]),row.x+5,row.y+19,1,flags[index]?CYAN:AMBER);
  }
  if(!count && !waiting) text("Use ENTER URL for a known JPEG endpoint",12,101,1,MUTED);
  CAM_REFRESH.draw("DISCOVER");CAM_URL.draw("ENTER URL",true,GREEN);
  CAM_PREVIOUS.draw("<");CAM_NEXT.draw(">");
}
void paintCameraUrl() {
  title("CAM / URL");
  if(presetNeedsAddress) text("Enter the camera or NVR IPv4 first",12,47,1,AMBER);
  else if(invalidUrl) text("Use http://IPv4[:port]/path on LAN",12,47,1,RED);
  else text("HTTP JPEG URL on this LAN",12,42,2,MUTED);
  CAM_PRESETS.draw("PRESETS");
  gradientRect(10,59,300,29,PANEL,DARK);
  canvas.drawRect(10,59,300,29,invalidUrl?RED:GRID);
  text(snapshotUrl+(urlLength>47?urlLength-47:0),17,70,1,ICE);
  paintKeyboard(urlKeyboard,false);
  CANCEL_KEY.draw("CANCEL");CONNECT.draw("FETCH JPEG",true,GREEN);
}
void paintCameraPresets() {
  title("CAM / PRESETS","BACK");
  for(size_t i=0;i<sizeof(CAMERA_PRESETS)/sizeof(*CAMERA_PRESETS);++i) {
    const Area row=presetRow(i);
    const auto &preset=CAMERA_PRESETS[i];
    gradientRect(row.x,row.y,row.w,row.h,PANEL,DARK);
    text(preset.label,row.x+7,row.y+2,2,ICE);
    text(fit(preset.path,row.w-14,1),row.x+7,row.y+21,1,MUTED);
  }
  text("Tapo C200: use a local NVR JPEG endpoint.",12,189,1,MUTED);
  text("Frigate: replace camera_name with your camera ID.",12,207,1,MUTED);
}
String cameraFailure(const CameraState &cam) {
  switch(cam.error) {
    case CAM_HTTP:return String("Camera returned HTTP ")+String(cam.httpStatus);
    case CAM_FORMAT:return "Expected a single JPEG image";
    case CAM_SIZE:return "Image exceeds 24 KiB";
    case CAM_TIMEOUT:return "Snapshot request timed out";
    case CAM_MEMORY:return "Insufficient memory for image";
    case CAM_ADDRESS:return "URL must be on the selected LAN";
    default:return "Could not reach the camera";
  }
}
void paintCameraPreview(const CameraState &cam,int tileTop,int tileHeight) {
  title("CAM / SNAPSHOT","BACK");
  if(cameraFrame && !paintCameraJpeg(*cameraFrame,tileTop,tileHeight)) {
    clearFrame();decodeFailed=true;
  }
  if(cameraFrame && tileTop+tileHeight>=240) framePainted=true;
  bool error=cam.operation==cameraOperation && cam.phase==CAM_ERROR;
  if(!cameraFrame) {
    text(ipText(selectedCameraIp?selectedCameraIp:selectedCamera.ip),12,51,2,MUTED);
    text(decodeFailed?"Use a smaller baseline JPEG":error?cameraFailure(cam):"Fetching JPEG...",12,116,2,
      error || decodeFailed?AMBER:CYAN);
  }
  const char *archive=previewArchive==SD_ARCHIVE_PENDING?"SD SAVING":
    previewArchive==SD_ARCHIVE_SAVED?"JPEG SAVED TO SD":previewArchive==SD_ARCHIVE_IMAGE_ONLY?"JPEG SAVED / LOG ERROR":
    previewArchive==SD_ARCHIVE_ERROR?"SD WRITE ERROR":previewArchive==SD_ARCHIVE_LOGGED?"CHECK LOGGED":
    cameraFrame && sdStorageStatus().phase!=SD_READY?"SD UNAVAILABLE":nullptr;
  if(archive) text(archive,12,194,1,previewArchive==SD_ARCHIVE_SAVED?GREEN:AMBER);
  CANCEL_KEY.draw("EDIT URL");CONNECT.draw("FETCH AGAIN",true,GREEN);
}
}

const char *hostMethods(uint8_t mask) {
  if((mask&(HOST_ARP|HOST_PING))==(HOST_ARP|HOST_PING)) return "ARP + ICMP";
  return mask&HOST_PING?"ICMP":"ARP";
}
bool lanActive() {return screen!=Screen::OFF;}
bool lanPrivateScreen() {return screen==Screen::KEY || cameraScreen();}
bool lanNeedsPaint() {return screen!=Screen::CAMERA_PREVIEW || !framePainted;}
bool lanShowingHosts() {return screen==Screen::LAN;}
void lanEnter(const uint8_t *bssid) {
  wipeEntry();listView=false;unsupported=false;apPage=hostPage=0;drawnEpoch=0;
  screen=Screen::PICKER;
  request=networkPickAP(bssid);
}
void lanExit() {
  closeCameras();wipeEntry();networkLeave();screen=Screen::OFF;
}
void lanDiscardEntry() {
  closeCameras();
  if(screen!=Screen::KEY) return;
  wipeEntry();screen=Screen::PICKER;
}
void lanUpdate(const NetworkState &network) {
  if(!current(network)) return;
  if(screen==Screen::CONNECT && network.connected) {screen=Screen::LAN;hostPage=0;}
  if(cameraScreen() && (!network.connected || network.epoch!=cameraEpoch)) closeCameras();
  if(screen==Screen::LAN && !network.connected && network.phase==NET_FAILED) screen=Screen::CONNECT;
  if(screen==Screen::CAMERA_PREVIEW && !cameraFrame && !decodeFailed &&
    network.camera.operation==cameraOperation && network.camera.phase==CAM_IMAGE)
    cameraFrame=cameraTakeImage(cameraOperation);
  if(screen==Screen::CAMERA_PREVIEW) {
    SdArchive archive=sdCameraArchive(cameraOperation);
    if(archive!=previewArchive) {previewArchive=archive;framePainted=false;}
  }
}
void lanPaint(const RadioSnapshot &state,uint32_t now,int tileTop,int tileHeight) {
  clearScene();
  switch(screen) {
    case Screen::PICKER:paintPicker(state.network);break;
    case Screen::KEY:paintPasskey();break;
    case Screen::CONNECT:paintConnect(state.network,now);break;
    case Screen::LAN:paintLAN(state,now);break;
    case Screen::CAMERAS:paintCameras(state,now);break;
    case Screen::CAMERA_URL:paintCameraUrl();break;
    case Screen::CAMERA_PRESETS:paintCameraPresets();break;
    case Screen::CAMERA_PREVIEW:paintCameraPreview(state.network.camera,tileTop,tileHeight);break;
    case Screen::OFF:break;
  }
  presentTile();
}

const Contact *lanTap(const RadioSnapshot &state,int x,int y,uint32_t now) {
  const NetworkState &net=state.network;
  switch(screen) {
    case Screen::PICKER:
      if(BACK.contains(x,y)) lanExit();
      else if(REFRESH.contains(x,y)) {apPage=0;unsupported=false;request=networkPickAP();}
      else if(AUTO_JOIN.contains(x,y)) networkEnable(!net.enabled);
      else if(current(net) && net.phase!=NET_PICKING) {
        int totalPages=pages(net.apCount,AP_ROWS);
        if(PREVIOUS_AP.contains(x,y)) apPage=(apPage+totalPages-1)%totalPages;
        else if(NEXT_AP.contains(x,y)) apPage=(apPage+1)%totalPages;
        else for(int row=0;row<AP_ROWS && apPage*AP_ROWS+row<net.apCount;++row) if(apRow(row).contains(x,y)) {
          const AccessPoint &ap=net.aps[apPage*AP_ROWS+row];
          unsupported=ap.security==AP_UNSUPPORTED;
          if(!unsupported) {chosen=ap;wipeEntry();screen=Screen::KEY;}
          break;
        }
      }
      break;
    case Screen::KEY:
      if(CANCEL_KEY.contains(x,y)) lanDiscardEntry();
      else if(CONNECT.contains(x,y)) {
        if(chosen.security==AP_OPEN || wlanPasskeyValid(passkey)) beginJoin();
        else {invalidKey=true;keyboard=3;}
      } else if(chosen.security!=AP_OPEN) {
        if(REVEAL.contains(x,y)) reveal=!reveal;
        else if(editKeyboard(x,y,keyboard,passkey,keyLength,WLAN_PASSKEY_MAX,true)) invalidKey=false;
      }
      break;
    case Screen::CONNECT:
      if(CANCEL_LINK.contains(x,y)) {request=networkCancelJoin();screen=Screen::PICKER;}
      else if(failed(net) && RETRY.contains(x,y)) {wipeEntry();screen=Screen::KEY;}
      break;
    case Screen::LAN: {
      if(INVENTORY.contains(x,y) && net.connected) {portScanOpenInventory(state);break;}
      if(BACK.contains(x,y) && net.connected) {
        cameraEpoch=net.epoch;cameraOperation=cameraDiscover(cameraEpoch);
        cameraPage=paintedCameraCount=0;screen=Screen::CAMERAS;break;
      }
      if(DISCONNECT.contains(x,y)) {request=networkCancelJoin();screen=Screen::PICKER;break;}
      if(SCAN.contains(x,y)) {networkPauseScan(!net.scanPaused);break;}
      if(RESCAN.contains(x,y)) {networkRescan();networkPauseScan(false);break;}
      if(VIEW.contains(x,y)) {listView=!listView;hostPage=0;drawnEpoch=0;break;}
      if(PREVIOUS_HOST.contains(x,y)) {hostPage=(hostPage+drawnPages-1)%drawnPages;drawnEpoch=0;break;}
      if(NEXT_HOST.contains(x,y)) {hostPage=(hostPage+1)%drawnPages;drawnEpoch=0;break;}
      if(!listView && Area{113,119,94,26}.contains(x,y)) return drawnHost(state,drawnGateway,now);
      for(int row=0;row<drawnCount;++row) {
        int px,py;
        mapPoint(row,px,py);
        if(listView?hostRow(row).contains(x,y):Area{px-20,py-16,41,34}.contains(x,y))
          return drawnHost(state,drawnIPs[row],now);
      }
      break;
    }
    case Screen::CAMERAS:
      if(BACK.contains(x,y)) closeCameras();
      else if(CAM_REFRESH.contains(x,y)) {
        cameraOperation=cameraDiscover(cameraEpoch);cameraPage=paintedCameraCount=0;
      } else if(CAM_URL.contains(x,y)) enterCameraUrl(0);
      else if(CAM_PREVIOUS.contains(x,y)) {cameraPage=(cameraPage+cameraPages-1)%cameraPages;paintedCameraCount=0;}
      else if(CAM_NEXT.contains(x,y)) {cameraPage=(cameraPage+1)%cameraPages;paintedCameraCount=0;}
      else for(int i=0;i<paintedCameraCount;++i) if(cameraRow(i).contains(x,y)) {selectCamera(paintedCameraIPs[i],net);break;}
      break;
    case Screen::CAMERA_URL:
      if(CANCEL_KEY.contains(x,y)) {invalidUrl=false;screen=Screen::CAMERAS;}
      else if(CAM_PRESETS.contains(x,y)) {
        char address[30];
        presetNeedsAddress=!snapshotAddress(address,net);
        if(!presetNeedsAddress) screen=Screen::CAMERA_PRESETS;
      }
      else if(CONNECT.contains(x,y)) {
        if(parseCameraUrl(snapshotUrl,selectedCamera) && cameraPeer(selectedCamera.ip,net.ip,net.mask)) fetchSnapshot();
        else invalidUrl=true;
      } else if(editKeyboard(x,y,urlKeyboard,snapshotUrl,urlLength,CAMERA_URL_LIMIT,false)) {
        invalidUrl=false;presetNeedsAddress=false;selectedCameraIp=0;
      }
      break;
    case Screen::CAMERA_PRESETS:
      if(BACK.contains(x,y)) screen=Screen::CAMERA_URL;
      else for(size_t i=0;i<sizeof(CAMERA_PRESETS)/sizeof(*CAMERA_PRESETS);++i) if(presetRow(i).contains(x,y)) {
        char address[30];
        if(snapshotAddress(address,net)) {
          urlLength=snprintf(snapshotUrl,sizeof(snapshotUrl),"%s%s",address,CAMERA_PRESETS[i].path);
          invalidUrl=false;selectedCameraIp=0;
        }
        screen=Screen::CAMERA_URL;
        break;
      }
      break;
    case Screen::CAMERA_PREVIEW:
      if(BACK.contains(x,y) || CANCEL_KEY.contains(x,y)) {
        clearFrame();cameraCancel(cameraEpoch);cameraOperation=0;
        screen=BACK.contains(x,y)?Screen::CAMERAS:Screen::CAMERA_URL;
      } else if(CONNECT.contains(x,y)) fetchSnapshot();
      break;
    case Screen::OFF:break;
  }
  return nullptr;
}
