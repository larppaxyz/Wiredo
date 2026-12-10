#include <Arduino.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>
#include <Preferences.h>
#include <algorithm>
#include "radio.h"
#include "tracker.h"
#include "demo.h"
#include "lan_ui.h"
#include "mac_vendor.h"
#include "sd_storage.h"
#include "snapshot_view.h"
#include "camera_detail.h"
#include "port_scan_ui.h"
#include "ui_theme.h"

TFT_eSPI display;
TFT_eSprite canvas(&display);
SPIClass touchBus(VSPI);
XPT2046_Touchscreen touch(33,36);
Preferences prefs;
RadioSnapshot state;
int listenMode=LISTEN_ALL,page=0;
bool paused=false,channelLock=false,listView=false,detail=false;
Contact selected{};
uint32_t lastPaint=0,lastTouch=0,lastLog=0,bootPressed=0;
uint16_t activity[32]={};
uint32_t activityAt=0,ledAt=0,seenNewWifi=0,seenNewBle=0;
int pendingRed=0,pendingBlue=0,pendingGreen=0,lastLedKind=2;
uint32_t seenNewNet=0;
bool ledOn=false,lastLedBlue=false,touchHeld=false,bootHandled=false;
bool sharedTouch=false;
bool displayFlipped=false;
int backlightPin=27;
struct Calibration {float ax,bx,cx,ay,by,cy; uint32_t magic;} cal{};
bool calibrating=false;
int calStep=0;
TS_Point calPoints[3];
const int targetX[3]={24,296,24},targetY[3]={24,24,216};
constexpr int SCREEN_WIDTH=320,SCREEN_HEIGHT=240;
constexpr int RADAR_X=99,RY=118,RR=83;
constexpr char APP_NAME[]="Wiredo";
constexpr uint32_t RADAR_SWEEP_MS=7200,RADAR_FRAME_MS=40,RADAR_FULL_REFRESH_MS=200;
constexpr int RADAR_BODY_TOP=31,RADAR_BODY_BOTTOM=212;
char rotatingName[33]={};
uint32_t nameStarted=0;
int rotatingRadio=0;
constexpr int TILE_HEIGHT=48;
int tileTop=0;
bool capturingFrame=false,diagnostics=false;
bool toolsMenu=false,diagnosticFromTools=false;
bool radarPartialFrame=false,radarWasVisible=false;
uint32_t lastRadarFullRefresh=0;
bool apDetail=false;
Contact radarAP{};
struct RadarHit {
  uint32_t ip;
  uint8_t id[6],x,y,radio;
};
constexpr uint8_t CAMERA_HIT=3;
RadarHit radarHits[CONTACT_LIMIT+CAMERA_MARK_LIMIT];
int radarHitCount=0;
struct RadarDot {
  uint16_t color,pulseColor;
  uint8_t x,y,oldX,oldY,radio,kind,pulseRadius;
  bool hot;
};
RadarDot radarDots[CONTACT_LIMIT+CAMERA_MARK_LIMIT];
struct RadarRay {uint8_t x,y;uint16_t color;};
constexpr int SWEEP_TRAIL=12;
RadarRay radarRays[SWEEP_TRAIL+1];
int radarDotCount=0,radarWifi=0,radarBle=0,radarNet=0,radarCameras=0;
int nameCount=0,nameIndex=-1,nameOverflow=0;
uint32_t nameDuration=4200;
SignalTracker tracker;
int savedMode=LISTEN_ALL;
bool savedPause=false,savedChannelLock=false,hunting=false;
uint8_t savedChannel=1;
uint32_t huntStarted=0,huntDeadline=0,frameCounter=0,frameAt=0,frameRate=0;
uint32_t diagAt=0,diagNewWifi=0,diagNewBle=0;
int previousListener=-1,previousNetPhase=-1;
uint16_t latencyHistory[60]={},bestLatency=65535;
int latencyCount=0;
uint32_t hostSampleAt=0,hostLastSample=0;
void paintHostTarget(uint32_t now);
void setMode(int m);
void enterLan(const uint8_t *bssid=nullptr);
bool sameContact(const Contact &a,const Contact &b) {
  return a.radio==b.radio && (a.radio==2?a.ip==b.ip && !memcmp(a.lanBssid,b.lanBssid,6):!memcmp(a.mac,b.mac,6));
}
String ipText(uint32_t ip) {
  if(!ip) return "--";
  return String(ip>>24)+"."+String((ip>>16)&255)+"."+String((ip>>8)&255)+"."+String(ip&255);
}
const char *netPhase() {
  if(paused) return "HELD";
  switch(state.network.phase) {
    case NET_SEARCH:return "SAVED AP SCAN";
    case NET_JOIN:return state.network.savedAutomatic?"SAVED JOIN":"JOINING";
    case NET_DHCP:return "GETTING IP";case NET_PICKING:return "AP SCAN";
    case NET_AP_LIST:return "AP PICKER";
    case NET_SCAN:return state.network.savedAutomatic?"SAVED LAN SCAN":"LAN SCAN";
    case NET_ONLINE:return "LINK ONLINE";
    case NET_NO_SAVED:return "NO SAVED AP";case NET_FAILED:return "LINK RETRY";
    case NET_DISABLED:return "AUTO OFF";default:return "WAITING";
  }
}
uint16_t radioColor(uint8_t radio) {return radio==2?AMBER:radio==1?BLUE:RED;}
char eventsLog[6][48]={};
int eventsCount=0;
DemoDirector demo;
LogoTap logoTap;
uint32_t frameNow=0,demoClickAt=0;
int demoPointerX=99,demoPointerY=118,demoListRow=0;
bool demoContextSaved=false;
struct DemoContext {int mode;bool paused,locked;uint8_t channel;} demoContext;
void paintDemoOverlay(uint32_t now);
void stopDemo(uint32_t now);
void toggleActorDemo(uint32_t now);
void cycleOperatingMode(uint32_t now);
void updateDemo(uint32_t now,bool blocked);
void closeTracking();
void updateTracking(uint32_t now);
void pushEvent(const String &event) {
  if(eventsCount==6) {memmove(eventsLog,eventsLog+1,5*sizeof(eventsLog[0]));eventsCount=5;}
  snprintf(eventsLog[eventsCount++],48,"%04lu // %s",millis()/1000,event.c_str());
}

uint16_t blend(uint16_t a,uint16_t b,float t) {
  t=constrain(t,0.0f,1.0f);
  int r=((a>>11)&31)+lround((((b>>11)&31)-int((a>>11)&31))*t);
  int g=((a>>5)&63)+lround((((b>>5)&63)-int((a>>5)&63))*t);
  int blue=(a&31)+lround(((b&31)-int(a&31))*t);
  return (r<<11)|(g<<5)|blue;
}
void gradientRect(int x,int y,int w,int h,uint16_t top,uint16_t bottom) {
  auto *pixels=static_cast<uint16_t *>(canvas.getPointer());
  int first=std::max(0,tileTop-y),last=std::min(h,tileTop+TILE_HEIGHT-y);
  int left=std::max(0,x),right=std::min(320,x+w);
  for(int row=first;row<last;++row) {
    uint16_t c=blend(top,bottom,float(row)/std::max(1,h-1));
    uint16_t swapped=(c>>8)|(c<<8);
    for(int col=left;col<right;++col) pixels[(y+row-tileTop)*320+col]=swapped;
  }
}
void presentTile() {
  paintDemoOverlay(frameNow);
  if(capturingFrame) Serial.write(static_cast<uint8_t *>(canvas.getPointer()),320*TILE_HEIGHT*2);
  else if(radarPartialFrame) {
    int top=std::max(tileTop,RADAR_BODY_TOP),bottom=std::min(tileTop+TILE_HEIGHT,RADAR_BODY_BOTTOM);
    canvas.resetViewport();
    if(bottom>top) canvas.pushSprite(0,top,0,top-tileTop,320,bottom-top);
  }
  else canvas.pushSprite(0,tileTop);
}
void clearScene() {
  canvas.resetViewport();canvas.setOrigin(0,-tileTop);
  gradientRect(0,0,320,240,0x0022,0x0823);
}
void radarField() {
  static uint16_t colors[256];
  static bool ready=false;
  if(!ready) {
    for(int i=0;i<256;++i) {
      uint16_t color=blend(0x0022,0x0967,i/255.0f);
      colors[i]=(color>>8)|(color<<8);
    }
    ready=true;
  }
  auto *pixels=static_cast<uint16_t *>(canvas.getPointer());
  for(int y=std::max(-RR,tileTop-RY);y<=std::min(RR,tileTop+TILE_HEIGHT-1-RY);++y) for(int x=-RR;x<=RR;++x) {
    int square=x*x+y*y;
    if(square<=RR*RR) {
      pixels[(RY+y-tileTop)*320+RADAR_X+x]=colors[255-square*255/(RR*RR)];
    }
  }
}

void text(const String &s,int x,int y,int font,int color,int bg) {
  if(bg<0) canvas.setTextColor(color);else canvas.setTextColor(color,bg);
  canvas.drawString(s,x,y,font);
}
String fit(const char *s,int width,int font) {
  String result(s);
  if(canvas.textWidth(result,font)<=width) return result;
  while(result.length() && canvas.textWidth(result+"..",font)>width) result.remove(result.length()-1);
  return result+"..";
}
String macText(const uint8_t *mac) {
  char s[18];snprintf(s,sizeof(s),"%02X:%02X:%02X:%02X:%02X:%02X",mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);return s;
}
const char *kindName(const Contact &c) {
  return c.radio==2?"Network host":c.radio==1?"BLE advertiser":c.kind==ACCESS_POINT?"Access point":c.kind==CLIENT?"Wi-Fi client":"Wi-Fi transmitter";
}
String contactName(const Contact &c) {
  if(c.name[0]) return c.name;
  if(c.radio==2) return String("HOST ")+ipText(c.ip);
  return String(c.radio?"BLE ":c.kind==ACCESS_POINT?"AP ":c.kind==CLIENT?"CLIENT ":"RF ")+macText(c.mac).substring(9);
}
bool visible(const Contact &c,uint32_t now) {
  return (listenMode==LISTEN_ALL || c.radio==listenMode-1) && (c.radio==2 || now-c.lastSeen<30000);
}
bool lanContactLinked(const Contact &c) {return state.network.connected && c.networkEpoch==state.network.epoch;}
int colorFor(const Contact &c,uint32_t now) {
  if(c.radio==2) return lanContactLinked(c)?AMBER:blend(BG,AMBER,0.55f);
  float fade=1.0f-constrain(float(now-c.lastSeen)/30000.0f,0.0f,1.0f);
  return blend(BG,radioColor(c.radio),0.18f+0.82f*fade*fade);
}
void cameraGlyph(int x,int y,bool retrieved,uint16_t color) {
  if(retrieved) {
    canvas.fillRect(x-5,y-3,9,7,color);
    canvas.fillTriangle(x+4,y-1,x+7,y-4,x+7,y+4,color);
    canvas.drawPixel(x-2,y,BG);
  } else {
    canvas.drawRect(x-5,y-3,9,7,color);
    canvas.drawTriangle(x+4,y-1,x+7,y-4,x+7,y+4,color);
  }
}
float angleFor(const uint8_t *id,uint32_t ip) {
  uint32_t hash=2166136261u;
  for(int i=0;i<6;++i) hash=(hash^id[i])*16777619u;
  if(ip) hash=(hash^ip)*16777619u;
  return (hash%3600)*0.00174532925f;
}
void rememberRadarHit(int x,int y,uint8_t radio,const uint8_t *id,uint32_t ip=0) {
  if(tileTop || capturingFrame) return;
  auto &hit=radarHits[radarHitCount++];
  hit.ip=ip;hit.x=x;hit.y=y;hit.radio=radio;
  memcpy(hit.id,id,sizeof(hit.id));
}
void button(int x,int y,int w,int h,const String &s,bool active,int color) {
  uint16_t top=active?blend(color,WHITE,0.15f):0x10A7;
  uint16_t bottom=active?blend(color,BG,0.43f):0x0022;
  gradientRect(x+3,y,w-6,h,top,bottom);
  gradientRect(x,y+3,w,h-6,top,bottom);
  canvas.drawRoundRect(x,y,w,h,4,active?blend(color,WHITE,0.35f):GRID);
  canvas.setTextColor(active?BG:WHITE);
  canvas.drawCentreString(s,x+w/2,y+(h-16)/2,2);
}
void cycleMode() {
  if(listenMode==LISTEN_BLE && demo.mode==DemoMode::MANUAL) enterLan();
  else setMode((listenMode+1)%3);
  Serial.printf("UI cycle mode=%d\n",listenMode);
}
void header(uint32_t now) {
  text(APP_NAME,10,3,4,ICE);
  text("RF",146,8,1,MUTED);text("FIELD",146,18,1,MUTED);
  int tint=listenMode==LISTEN_NET?AMBER:listenMode==LISTEN_WIFI?RED:listenMode==LISTEN_BLE?BLUE:CYAN;
  // One circular-arrow control cycles ALL -> WLAN -> BLE -> NET.
  int cx=207,cy=15;
  for(int i=0;i<24;++i) {
    float a=(35+i*12)*0.0174532925f,b=(35+(i+1)*12)*0.0174532925f;
    canvas.drawLine(cx+lround(cos(a)*9),cy+lround(sin(a)*9),cx+lround(cos(b)*9),cy+lround(sin(b)*9),tint);
  }
  canvas.fillTriangle(cx+9,cy-7,cx+13,cy-2,cx+5,cy-2,tint);
  text(listenMode==LISTEN_ALL?"ALL":listenMode==LISTEN_WIFI?"WLAN":listenMode==LISTEN_BLE?"BLE":"NET",224,12,1,tint);
  float breathe=0.35f+0.65f*(0.5f+0.5f*sin(now*0.005f));
  canvas.fillCircle(268,15,2,paused?AMBER:blend(BG,GREEN,breathe));
  if(paused) canvas.fillTriangle(287,8,287,22,298,15,AMBER);
  else {canvas.fillRect(286,8,4,14,MUTED);canvas.fillRect(294,8,4,14,MUTED);}
  for(int x=10;x<310;++x) canvas.drawPixel(x,30,blend(BG,GRID,sin(float(x-10)*3.14159265f/300)));
}
bool knownName(const Contact &c) {
  bool nonspace=false;
  for(const char *p=c.name;*p;++p) if(*p!=' ' && *p!='?') nonspace=true;
  if(!nonspace) return false;
  size_t n=strlen(c.name);
  if(n==17) {
    bool mac=true;
    for(size_t i=0;i<n;++i) {
      if(i%3==2) mac &= c.name[i]==':' || c.name[i]=='-';
      else mac &= isxdigit(uint8_t(c.name[i]))!=0;
    }
    if(mac) return false;
  }
  if(n==12) {
    bool mac=true;for(size_t i=0;i<n;++i) mac &= isxdigit(uint8_t(c.name[i]))!=0;
    if(mac) return false;
  }
  return true;
}
void prepareNames(uint32_t now) {
  int named[CONTACT_LIMIT],count=0;
  for(int i=0;i<state.count;++i) if(visible(state.contacts[i],now) && knownName(state.contacts[i])) {
    bool duplicate=false;
    for(int j=0;j<count;++j) if(!strcmp(state.contacts[i].name,state.contacts[named[j]].name)) {duplicate=true;break;}
    if(!duplicate) named[count++]=i;
  }
  nameCount=count;
  if(!count) {rotatingName[0]=0;return;}
  std::sort(named,named+count,[](int a,int b){return strcmp(state.contacts[a].name,state.contacts[b].name)<0;});
  nameIndex=-1;
  for(int i=0;i<count;++i) if(!strcmp(rotatingName,state.contacts[named[i]].name)) {nameIndex=i;break;}
  if(nameIndex<0 || now-nameStarted>=nameDuration) {
    nameIndex=nameIndex<0?0:(nameIndex+1)%count;
    memcpy(rotatingName,state.contacts[named[nameIndex]].name,sizeof(rotatingName));
    rotatingRadio=state.contacts[named[nameIndex]].radio;nameStarted=now;
    if(!capturingFrame) Serial.printf("NAME slot=%d/%d radio=%d\n",nameIndex+1,count,rotatingRadio);
  }
  nameOverflow=std::max(0,canvas.textWidth(rotatingName,2)-103);
  nameDuration=std::max(4200,2000+nameOverflow*30);
}
void paintNames(uint32_t now) {
  gradientRect(197,163,113,39,0x10A6,0x0022);
  if(tileTop==144) text(nameCount?String("KNOWN ")+String(nameIndex+1)+"/"+String(nameCount):String("KNOWN NAMES"),201,164,1,MUTED);
  if(!nameCount) return;
  uint32_t elapsed=now-nameStarted;
  float fade=std::min(1.0f,std::min(float(elapsed)/400.0f,float(nameDuration-elapsed)/400.0f));
  int offset=lround(nameOverflow*constrain(float(int(elapsed)-850)/float(nameDuration-1700),0.0f,1.0f));
  canvas.setViewport(200,176-tileTop,106,19,false);canvas.setOrigin(0,-tileTop);
  text(rotatingName,202-offset,177,2,blend(BG,rotatingRadio?BLUE:ICE,fade));
  canvas.resetViewport();canvas.setOrigin(0,-tileTop);
  if(tileTop==192) {
    static uint16_t progressColors[2][104];
    static bool ready=false;
    if(!ready) {
      for(int x=0;x<104;++x) {
        progressColors[0][x]=blend(GRID,CYAN,float(x)/104);
        progressColors[1][x]=blend(GRID,BLUE,float(x)/104);
      }
      ready=true;
    }
    int width=std::min(104,int(elapsed*104/nameDuration));
    for(int x=0;x<width;++x) canvas.drawPixel(201+x,199,progressColors[rotatingRadio!=0][x]);
  }
}
void prepareRadar(uint32_t now) {
  // The five display tiles share one set of projected points and trail colors.
  static uint16_t trail[SWEEP_TRAIL]={};
  if(!trail[0]) for(int i=0;i<SWEEP_TRAIL;++i)
    trail[i]=blend(TRAIL,GREEN,powf(1.0f-float(i)/SWEEP_TRAIL,2.4f));
  float sweep=(now%RADAR_SWEEP_MS)*(6.2831853f/RADAR_SWEEP_MS)-1.5707963f;
  for(int i=0;i<=SWEEP_TRAIL;++i) {
    float angle=i==SWEEP_TRAIL?sweep:sweep-i*0.035f;
    int radius=i==SWEEP_TRAIL?RR:RR-1;
    radarRays[i]={uint8_t(RADAR_X+lroundf(cosf(angle)*radius)),uint8_t(RY+lroundf(sinf(angle)*radius)),
      i==SWEEP_TRAIL?uint16_t(GREEN):trail[i]};
  }

  radarDotCount=radarWifi=radarBle=radarNet=radarCameras=0;
  for(int i=0;i<state.count;++i) {
    const Contact &c=state.contacts[i];
    if(!visible(c,now)) continue;
    if(c.radio==2) ++radarNet;else if(c.radio==1) ++radarBle;else ++radarWifi;
    if(c.radio==2 && listenMode==LISTEN_ALL && state.network.cameraMarks.find(c.lanBssid,c.ip,now)) continue;
    const uint8_t *id=c.radio==2?c.lanBssid:c.mac;
    float angle=angleFor(id,c.radio==2?c.ip:0),dx=cosf(angle),dy=sinf(angle);
    float radius=c.radio==2?48+(c.ip%27):constrain((-c.signal-28.0f)*0.9f,14.0f,79.0f);
    auto &dot=radarDots[radarDotCount++];
    dot.x=RADAR_X+lroundf(dx*radius);dot.y=RY+lroundf(dy*radius);
    dot.oldX=dot.x;dot.oldY=dot.y;
    if(c.radio!=2) {
      float oldRadius=constrain((-c.previousSignal-28.0f)*0.9f,14.0f,79.0f);
      dot.oldX=RADAR_X+lroundf(dx*oldRadius);dot.oldY=RY+lroundf(dy*oldRadius);
    }
    uint32_t age=now-c.lastSeen;
    dot.radio=c.radio;dot.kind=c.kind;dot.color=colorFor(c,now);
    dot.pulseRadius=age<650?4+age/140:0;
    if(dot.pulseRadius) dot.pulseColor=blend(BG,dot.color,1.0f-float(age)/700.0f);
    dot.hot=age<160;
    rememberRadarHit(dot.x,dot.y,c.radio,id,c.ip);
  }
  if(listenMode==LISTEN_ALL) {
    const auto &marks=state.network.cameraMarks;
    for(int i=0;i<marks.size();++i) {
      const auto &mark=marks[i];
      uint32_t age=now-mark.seen;
      if(age>=CAMERA_MARK_LIFETIME) continue;
      float angle=angleFor(mark.bssid,mark.ip);
      int radius=48+mark.ip%27;
      auto &dot=radarDots[radarDotCount++];
      dot.x=RADAR_X+lroundf(cosf(angle)*radius);dot.y=RY+lroundf(sinf(angle)*radius);
      dot.oldX=dot.x;dot.oldY=dot.y;dot.pulseRadius=0;dot.hot=false;
      dot.radio=CAMERA_HIT;dot.kind=mark.retrieved;
      float fade=1.0f-float(age)/CAMERA_MARK_LIFETIME;
      dot.color=blend(BG,mark.retrieved?GREEN:AMBER,0.25f+0.75f*fade);
      rememberRadarHit(dot.x,dot.y,CAMERA_HIT,mark.bssid,mark.ip);
      ++radarCameras;
    }
  }
  prepareNames(now);
}
bool radarTileIntersects(int top,int bottom) {
  return bottom>=tileTop && top<tileTop+TILE_HEIGHT;
}
void paintRadarPlot() {
  radarField();
  for(int r:{27,55,83}) if(radarTileIntersects(RY-r,RY+r)) canvas.drawCircle(RADAR_X,RY,r,GRID);
  canvas.drawFastHLine(RADAR_X-RR,RY,RR*2,GRID);
  canvas.drawFastVLine(RADAR_X,RY-RR,RR*2,GRID);
  for(int i=SWEEP_TRAIL-1;i>=0;--i) {
    const auto &ray=radarRays[i];
    if(radarTileIntersects(std::min<int>(RY,ray.y),std::max<int>(RY,ray.y)))
      canvas.drawLine(RADAR_X,RY,ray.x,ray.y,ray.color);
  }
  const auto &head=radarRays[SWEEP_TRAIL];
  if(radarTileIntersects(std::min<int>(RY,head.y),std::max<int>(RY,head.y)))
    canvas.drawLine(RADAR_X,RY,head.x,head.y,head.color);
  for(int i=0;i<radarDotCount;++i) {
    const auto &dot=radarDots[i];
    int x=dot.x,y=dot.y,pad=std::max<int>(4,dot.pulseRadius);
    if(!radarTileIntersects(std::min(y-pad,int(dot.oldY)),std::max(y+pad,int(dot.oldY)))) continue;
    if(dot.radio==CAMERA_HIT) {cameraGlyph(x,y,dot.kind,dot.color);continue;}
    if(dot.oldX!=x || dot.oldY!=y) canvas.drawLine(x,y,dot.oldX,dot.oldY,dot.color);
    if(dot.pulseRadius) canvas.drawCircle(x,y,dot.pulseRadius,dot.pulseColor);
    if(dot.radio==2) canvas.drawTriangle(x,y-4,x-4,y+3,x+4,y+3,dot.color);
    else if(dot.radio==1) {canvas.fillTriangle(x,y-3,x-3,y,x,y+3,dot.color);canvas.fillTriangle(x,y-3,x+3,y,x,y+3,dot.color);}
    else if(dot.kind==ACCESS_POINT) canvas.fillRect(x-2,y-2,5,5,dot.color);
    else canvas.fillCircle(x,y,2,dot.color);
    if(dot.hot) canvas.drawPixel(x,y,WHITE);
  }
  canvas.fillCircle(RADAR_X,RY,3,GREEN);
}
void paintRadar(uint32_t now) {
  clearScene();
  if(tileTop==0) {prepareRadar(now);if(!radarPartialFrame) header(now);}
  if(radarTileIntersects(RY-RR,RY+RR)) paintRadarPlot();
  if(tileTop==0) {
    text("SIGNAL",12,35,1,MUTED);
    text("CONTACTS",202,39,1,MUTED);
  }
  canvas.drawFastVLine(188,39,166,GRID);
  if(radarTileIntersects(51,97)) {
    text(String(radarWifi+radarBle+radarNet),200,52,4,ICE);
    if(listenMode==LISTEN_ALL) {
      cameraGlyph(257,62,false,AMBER);
      text(String("CAM ")+String(radarCameras),269,58,1,AMBER);
    }
    text("W"+String(radarWifi),201,82,2,RED);
    text("B"+String(radarBle),245,82,2,BLUE);text("N"+String(radarNet),283,82,2,AMBER);
  }
  if(radarTileIntersects(106,162)) {
    text(String(state.rateWifi+state.rateBle)+" RX/s",201,106,2,GREEN);
    static uint16_t barColors[23];
    if(!barColors[22]) for(int i=0;i<=22;++i) barColors[i]=blend(TRAIL,GREEN,float(i)/22.0f);
    uint16_t peak=1;
    for(int i=0;i<32;++i) peak=std::max(peak,activity[i]);
    for(int i=0;i<32;++i) {
      int height=activity[i]*22/peak;
      for(int h=0;h<=height;++h) canvas.drawFastHLine(201+i*3,151-h,2,barColors[(h+1)*22/(height+1)]);
    }
    canvas.drawFastHLine(201,152,97,GRID);
    text(state.listener==3?netPhase():state.listener==1?"BLE LISTEN":String(state.network.connected?"LINK CH ":"CH ")+String(state.channel)+(channelLock?" LOCK":state.network.connected?"":" HOP"),201,155,1,MUTED);
  }
  if(radarTileIntersects(163,201)) paintNames(now);
  if(tileTop==192) {
    text("RF SIGNAL / NET LOGICAL",13,204,1,MUTED);
    text(String("SYS ")+String(ESP.getFreeHeap()/1024)+"K "+String(frameRate)+"FPS",201,204,1,MUTED);
    if(!radarPartialFrame) {
      button(10,217,88,21,"LIST");
      button(104,217,102,21,"TOOLS",false,GREEN);
      button(212,217,98,21,"CLEAR");
    }
  }
  presentTile();
}
int sortedContacts(int *indices,uint32_t now) {
  int n=0;for(int i=0;i<state.count;++i) if(visible(state.contacts[i],now)) indices[n++]=i;
  std::sort(indices,indices+n,[](int a,int b){
    const Contact &left=state.contacts[a],&right=state.contacts[b];
    if((left.radio==2)!=(right.radio==2)) return left.radio!=2;
    return left.radio==2?left.ip<right.ip:left.signal>right.signal;
  });return n;
}
void paintList(uint32_t now) {
  clearScene();header(now);
  int indices[CONTACT_LIMIT];int n=sortedContacts(indices,now),pages=std::max(1,(n+4)/5);
  page=constrain(page,0,pages-1);
  for(int row=0;row<5;++row) {
    int i=page*5+row,y=38+row*34;if(i>=n) break;
    const Contact &c=state.contacts[indices[i]];
    canvas.fillRoundRect(10,y,300,32,4,PANEL);
    canvas.fillRect(10,y+6,2,20,radioColor(c.radio));
    text(fit(contactName(c).c_str(),220),19,y+1,2,WHITE,PANEL);
    text(c.radio==2?(c.method&HOST_PING?String(c.latency)+"ms":String("ARP")):String(c.rssi),265,y+1,2,radioColor(c.radio),PANEL);
    text(String(kindName(c))+" / "+String(c.packets)+" RX",19,y+20,1,MUTED,PANEL);
  }
  if(!n) {
    text("LISTENING TO THE AIR",37,104,2,GREEN);
    text("Contacts appear when they transmit",38,140,1,MUTED);
  }
  button(10,217,40,21,"<");button(55,217,40,21,">");
  text(String(page+1)+"/"+String(pages),104,219,1,MUTED);
  button(145,217,79,21,"RADAR");button(230,217,80,21,"CLEAR");
  presentTile();
}
void paintDetail(uint32_t now) {
  if(selected.radio==2) {paintHostTarget(now);return;}
  clearScene();
  uint32_t age=now-selected.lastSeen;
  bool fresh=age<=2000 && !paused;
  uint16_t tint=selected.radio?BLUE:CYAN;
  const char *status=paused?"HELD":hunting?"HUNTING":age>12000?"LOST":fresh?"LOCKED":"FADING";
  int statusColor=paused?AMBER:age>12000?RED:fresh?GREEN:AMBER;
  text(APP_NAME,10,3,4,ICE);text("TRACK",197,13,1,tint);
  button(256,5,54,24,"BACK");
  text(fit(contactName(selected).c_str(),296),12,36,2,ICE);
  text(macText(selected.mac)+String(selected.radio?" / BLE":" / CH "+String(selected.channel)),12,57,1,MUTED);
  text(fresh?"LIVE RSSI":"LAST RSSI",12,69,1,MUTED);
  text(String(selected.rssi)+" dBm",12,80,4,fresh?tint:MUTED);
  float pulse=0.4f+0.6f*(0.5f+0.5f*sin(now*0.007f));
  canvas.drawRect(190,76,118,46,blend(BG,statusColor,pulse));
  text(status,199,79,2,statusColor);
  float trend=tracker.trend();
  const char *direction=!fresh?"NO FRESH SIGNAL":!tracker.trendReady()?"ACQUIRING TREND":trend>1.5f?"SIGNAL STRONGER":trend<-1.5f?"SIGNAL WEAKER":"SIGNAL STEADY";
  text(direction,198,103,1,!fresh?MUTED:trend>1.5f?GREEN:trend<-1.5f?AMBER:MUTED);
  int strength=constrain(int((tracker.signal+100)*168/70),0,168);
  gradientRect(12,112,168,9,BG,GRID);
  for(int x=0;x<strength;++x) canvas.drawFastVLine(12+x,112,9,blend(BEAM,tint,float(x)/168));
  for(int x=0;x<=168;x+=28) canvas.drawFastVLine(12+x,124,3,GRID);
  text(String("PEAK ")+(tracker.strongest>-127?String(tracker.strongest):String("--")),12,130,1,MUTED);
  float delta=tracker.signal-tracker.baseline;
  text(String("ZERO ")+(delta>=0?"+":"")+String(delta,1)+"dB",104,130,1,MUTED);
  text(String(tracker.rate)+" OBS/s",224,130,1,GREEN);
  text("RSSI TRACE / 15s",12,144,1,MUTED);
  for(int y:{155,173,191}) canvas.drawFastHLine(12,y,296,GRID);
  for(int i=1;i<tracker.count;++i) {
    if(tracker.samples[i-1]==SignalTracker::GAP || tracker.samples[i]==SignalTracker::GAP) continue;
    int y0=191-constrain(int(tracker.samples[i-1])+100,0,70)*36/70;
    int y1=191-constrain(int(tracker.samples[i])+100,0,70)*36/70;
    canvas.drawLine(12+(i-1)*5,y0,12+i*5,y1,tint);
  }
  text("AGE "+String(age/1000.0f,1)+"s",12,199,1,fresh?GREEN:MUTED);
  text("OBS "+String(tracker.observations),94,199,1,MUTED);
  text("SIGNAL / NOT RANGE",201,199,1,MUTED);
  button(10,217,88,21,"ZERO");
  button(104,217,102,21,hunting?"HUNTING":"HUNT",hunting,AMBER);
  button(212,217,98,21,paused?"RESUME":"HOLD",paused,AMBER);
  presentTile();
}
void metricCard(int x,int y,const char *label,const String &value,uint16_t tint) {
  gradientRect(x,y,96,36,0x10A6,0x0022);
  canvas.drawFastHLine(x,y,12,tint);canvas.drawFastVLine(x,y,7,tint);
  canvas.drawFastHLine(x+84,y+35,12,GRID);
  text(label,x+6,y+4,1,MUTED);text(value,x+6,y+15,2,tint);
}
void paintTools() {
  clearScene();
  text("TOOLS",10,3,4,ICE);
  button(245,4,65,30,"BACK");
  button(10,48,300,42,"DIAG",false,GREEN);
  button(10,102,300,42,"PORT SCAN",false,AMBER);
  button(10,156,300,42,"LAN INVENTORY",false,CYAN);
  presentTile();
}
void paintDiagnostics(uint32_t now) {
  clearScene();header(now);
  metricCard(10,39,"HEAP FREE",String(ESP.getFreeHeap()/1024.0f,1)+"K",CYAN);
  metricCard(112,39,"FRAME SYNC",String(frameRate)+" FPS",ICE);
  metricCard(214,39,"RX PIPE",String(state.rateWifi+state.rateBle)+"/s",GREEN);
  metricCard(10,80,"QUEUE DROP",String(state.dropped),state.dropped?AMBER:GREEN);
  metricCard(112,80,"RF FAULT",String(state.errors),state.errors?RED:GREEN);
  metricCard(214,80,"UPTIME",String(now/60000)+":"+(now/1000%60<10?"0":"")+String(now/1000%60),BLUE);
  text("CHANNEL MATRIX // OBSERVED HEADERS",12,122,1,MUTED);
  uint16_t peak=1;for(int i=1;i<=13;++i) peak=std::max(peak,state.channelActivity[i]);
  for(int i=1;i<=13;++i) {
    int height=state.channelActivity[i]*25/peak,x=17+(i-1)*22;
    for(int h=0;h<=height;++h) canvas.drawFastHLine(x,160-h,14,blend(TRAIL,i==state.channel?CYAN:GREEN,float(h+1)/(height+1)));
    text(String(i),x+2,164,1,i==state.channel?CYAN:MUTED);
  }
  SdStatus sd=sdStorageStatus();
  const char *storage=sd.phase==SD_READY?"READY":sd.phase==SD_MOUNTING?"MOUNT":sd.phase==SD_RETRY?"RETRY":"OFF";
  text("SD "+String(storage)+"  AP:"+String(sd.networks)+"  LAN:"+String(sd.hosts)+
    "  KEY:"+String(sd.logins)+"  JPG:"+String(sd.images),12,178,1,sd.phase==SD_READY?GREEN:AMBER);
  for(int row=0;row<2;++row) {
    int i=eventsCount-2+row;
    if(i>=0) text(fit(eventsLog[i],296,1),12,190+row*10,1,row==1?CYAN:MUTED);
  }
  button(10,217,65,21,diagnosticFromTools?"TOOLS":"RADAR");
  button(80,217,76,21,channelLock?"UNLOCK":"CH LOCK",channelLock,GREEN);
  button(161,217,64,21,"CLEAR");
  button(230,217,80,21,"SNAPS",false,AMBER);
  presentTile();
}
void paintHostTarget(uint32_t now) {
  clearScene();uint32_t age=now-selected.lastSeen;
  bool linked=lanContactLinked(selected);
  bool lan=lanActive(),held=lan?state.network.scanPaused:paused;
  bool hasPing=(selected.method&HOST_PING)!=0;
  bool fresh=linked && !held && hasPing && now-selected.lastPing<3000;
  text(lan?"LAN / HOST":APP_NAME,10,3,4,ICE);
  button(245,4,65,30,"BACK");
  text(ipText(selected.ip),12,38,4,ICE);
  const char *vendor=macVendor(selected.mac);
  String identity=selected.name[0]?String("NAME  ")+selected.name:
    vendor?String("VENDOR  ")+vendor:String("HOSTNAME UNAVAILABLE");
  text(fit(identity.c_str(),296,1),12,63,1,selected.name[0]?CYAN:MUTED);
  if(hasHostMac(selected.mac)) {
    String address=String("MAC   ")+macText(selected.mac);
    if(selected.mac[0]&2) address+=" / LOCAL";
    text(address,12,74,1,MUTED);
  }
  text(hasPing?String(selected.latency)+" ms":String("-- ms"),12,84,4,fresh?AMBER:MUTED);
  text(!linked?"LAST SCAN":held?"PAUSED":fresh?"LIVE REPLY":hasPing?"LAST PING":"ARP ONLY",211,90,2,fresh?GREEN:AMBER);
  text(String("DISCOVERY / ")+hostMethods(selected.method),12,116,1,MUTED);
  if(selected.name[0] && vendor) text(fit((String("VENDOR  ")+vendor).c_str(),208,1),12,126,1,MUTED);
  button(228,113,82,21,"PORTS",false,linked?AMBER:MUTED);
  text("PING TRACE / 60s",12,135,1,MUTED);
  uint16_t maximum=20;for(int i=0;i<latencyCount;++i) if(latencyHistory[i]!=65535) maximum=std::max(maximum,latencyHistory[i]);
  for(int y:{150,170,190}) canvas.drawFastHLine(12,y,296,GRID);
  for(int i=1;i<latencyCount;++i) if(latencyHistory[i]!=65535 && latencyHistory[i-1]!=65535)
    canvas.drawLine(12+(i-1)*5,190-latencyHistory[i-1]*40/maximum,12+i*5,190-latencyHistory[i]*40/maximum,AMBER);
  text("AGE "+String(age/1000.0f,1)+"s",12,200,1,MUTED);
  text("BEST "+(bestLatency==65535?String("--"):String(bestLatency)+"ms"),111,200,1,MUTED);
  text(linked?fit(state.network.ssid,105,1):macText(selected.lanBssid),203,200,1,MUTED);
  button(10,217,88,21,"PING");button(104,217,102,21,"RESCAN");
  button(212,217,98,21,held?"RESUME":"PAUSE",held,AMBER);presentTile();
}
void drawCalibration() {
  canvas.fillSprite(BG);
  text("Touch setup",90,88,4,ICE);
  text("Hold stylus briefly on cross",51,124,2,MUTED);
  text(String(calStep+1)+" / 3",142,151,2,CYAN);
  int x=targetX[calStep],y=targetY[calStep];
  canvas.drawCircle(x,y,12,CYAN);canvas.drawFastHLine(x-17,y,35,CYAN);canvas.drawFastVLine(x,y-17,35,CYAN);
  presentTile();
}
void paintAccessPoint(uint32_t now) {
  clearScene();
  text("RADAR / WLAN",10,3,4,ICE);
  button(245,4,65,30,"BACK");
  canvas.drawFastHLine(10,36,300,GRID);
  text(fit(radarAP.name[0]?radarAP.name:"Unnamed network",296,4),12,49,4,ICE);
  gradientRect(10,83,300,94,PANEL,DARK);
  text("BSSID",18,94,1,MUTED);text(macText(radarAP.mac),18,108,2,ICE);
  text("CHANNEL",18,140,1,MUTED);text(String(radarAP.channel),18,152,2,CYAN);
  text("SIGNAL",104,140,1,MUTED);text(String(radarAP.rssi)+" dBm",104,152,2,RED);
  text("LAST SEEN",213,140,1,MUTED);text(String((now-radarAP.lastSeen)/1000)+" s ago",213,152,2,ICE);
  button(10,212,300,25,"TRACK SIGNAL",false,RED);
  presentTile();
}
bool radarDetailsActive() {return cameraDetailActive() || apDetail;}
bool radarVisible() {
  return !calibrating && !detail && !lanActive() && !diagnostics && !toolsMenu && !portScanVisible() &&
    !listView && !snapshotViewActive() && !radarDetailsActive();
}
void closeRadarDetails() {
  if(cameraDetailActive()) {cameraDetailClose();radioPause(paused);}
  apDetail=false;
}
void renderFrame(uint32_t now) {
  frameNow=now;
  if(!capturingFrame) {
    radarHitCount=0;
    bool showRadar=radarVisible();
    // The sweep needs fresh pixels every frame. Header and footer can share a slower refresh.
    radarPartialFrame=showRadar && radarWasVisible && demo.mode!=DemoMode::ACTOR &&
      !logoTap.active && now-lastRadarFullRefresh<RADAR_FULL_REFRESH_MS;
    if(showRadar && !radarPartialFrame) lastRadarFullRefresh=now;
    radarWasVisible=showRadar;
  }
  for(tileTop=0;tileTop<240;tileTop+=TILE_HEIGHT) {
    canvas.resetViewport();canvas.setOrigin(0,-tileTop);
    if(calibrating) drawCalibration();
    else if(portScanVisible()) portScanPaint(state,tileTop);
    else if(snapshotViewActive()) snapshotViewPaint(tileTop,TILE_HEIGHT);
    else if(cameraDetailActive()) cameraDetailPaint(tileTop,TILE_HEIGHT);
    else if(apDetail) paintAccessPoint(now);
    else if(detail) paintDetail(now);
    else if(lanActive()) lanPaint(state,now,tileTop,TILE_HEIGHT);
    else if(diagnostics) paintDiagnostics(now);
    else if(toolsMenu) paintTools();
    else if(listView) paintList(now);
    else paintRadar(now);
  }
  tileTop=0;radarPartialFrame=false;
}
void paintCalibration() {renderFrame(millis());}
int orientCoordinate(int coordinate,int extent) {
  return displayFlipped?extent-1-coordinate:coordinate;
}
void flipDisplay(uint32_t now) {
  displayFlipped=!displayFlipped;
  prefs.putBool("flip180",displayFlipped);
  display.setRotation(displayFlipped?3:1);
  radarWasVisible=false;
  renderFrame(now);
  lastPaint=now;
}
void beginCalibration() {
  portScanClose();
  stopDemo(millis());demo.activity(millis());
  if(detail) closeTracking();
  closeRadarDetails();
  if(snapshotViewActive()) {snapshotViewClose();radioPause(paused);}
  lanDiscardEntry();
  calibrating=true;calStep=0;detail=false;paintCalibration();
  Serial.println("CALIBRATION: hold stylus briefly on each cross");
}
bool finishCalibration() {
  float x0=calPoints[0].x,y0=calPoints[0].y,ux=calPoints[1].x-x0,uy=calPoints[1].y-y0;
  float vx=calPoints[2].x-x0,vy=calPoints[2].y-y0,det=ux*vy-vx*uy;
  float norm=sqrt((ux*ux+uy*uy)*(vx*vx+vy*vy));
  if(fabs(det)<100000 || norm<100000 || fabs(det)/norm<0.80f) {
    Serial.println("CAL rejected: tap each cross carefully");return false;
  }
  // Store calibration in the original landscape orientation for either mount.
  int baseX=orientCoordinate(targetX[0],SCREEN_WIDTH),baseY=orientCoordinate(targetY[0],SCREEN_HEIGHT);
  int spanX=orientCoordinate(targetX[1],SCREEN_WIDTH)-baseX,spanY=orientCoordinate(targetY[2],SCREEN_HEIGHT)-baseY;
  cal.ax=spanX*vy/det;cal.bx=-spanX*vx/det;cal.cx=baseX-cal.ax*x0-cal.bx*y0;
  cal.ay=-spanY*uy/det;cal.by=spanY*ux/det;cal.cy=baseY-cal.ay*x0-cal.by*y0;cal.magic=0x45535033;
  prefs.putBytes("cal",&cal,sizeof(cal));
  canvas.fillSprite(BG);display.fillScreen(BG);
  Serial.println("CALIBRATION saved and framebuffer cleared");return true;
}
void setMode(int m) {
  listenMode=m;radioSetMode(m);page=0;rotatingName[0]=0;nameStarted=0;radarHitCount=0;radarWasVisible=false;
}
void enterLan(const uint8_t *bssid) {
  if(lanActive()) return;
  if(detail) closeTracking();
  diagnostics=false;listView=false;toolsMenu=false;
  lanEnter(bssid);setMode(LISTEN_NET);
}
void exitLan() {
  if(!lanActive()) return;
  if(detail) closeTracking();
  lanExit();setMode(LISTEN_ALL);
}
void openContact(const Contact &c) {
  if(detail) closeTracking();
  selected=c;detail=true;hunting=false;
  latencyCount=0;bestLatency=65535;hostSampleAt=millis();hostLastSample=0;
  bool linkedHost=c.radio==2 && lanContactLinked(c);
  networkTrack(linkedHost?c.ip:0,c.networkEpoch);
  if(lanActive()) return;
  savedMode=listenMode;savedPause=paused;savedChannelLock=channelLock;savedChannel=state.channel;
  if(c.radio==2 && !linkedHost) return;
  paused=false;
  tracker.reset(c.signal,c.packets,millis());
  radioPause(false);radioSetMode(c.radio==2?LISTEN_NET:c.radio==1?LISTEN_BLE:LISTEN_WIFI);
  if(!c.radio) {radioLockChannel(true);radioSetChannel(c.channel);}
  pushEvent(c.radio==2?"TRACK // LOCAL HOST":c.radio==1?"TRACK // BLE LOCK":"TRACK // WLAN CH "+String(c.channel));
  Serial.printf("TRACK open radio=%d channel=%d\n",c.radio,c.channel);
}
void closeTracking() {
  detail=false;hunting=false;networkTrack(0);
  if(lanActive()) return;
  setMode(savedMode);paused=savedPause;channelLock=savedChannelLock;
  radioPause(paused);radioLockChannel(channelLock);radioSetChannel(savedChannel);
  pushEvent("TRACK // SCAN RESTORED");
  Serial.println("TRACK closed; scan restored");
}
void startHunt() {
  if(!detail) return;
  if(lanActive()) {networkRescan();networkPauseScan(false);return;}
  if(selected.radio==2) {paused=false;radioPause(false);networkRescan();return;}
  paused=false;radioPause(false);hunting=true;huntStarted=millis();huntDeadline=huntStarted+8000;
  if(!selected.radio) radioLockChannel(false);
  pushEvent("TRACK // REACQUIRE START");
}
void updateTracking(uint32_t now) {
  if(!detail) return;
  uint32_t previousEpoch=selected.networkEpoch;
  for(int i=0;i<state.count;++i) if(sameContact(selected,state.contacts[i])) {
    selected=state.contacts[i];break;
  }
  if(selected.radio==2) {
    bool sameNetwork=lanContactLinked(selected);
    if(!sameNetwork) networkTrack(0);
    else if(previousEpoch!=selected.networkEpoch) networkTrack(selected.ip,selected.networkEpoch);
    if(now-hostSampleAt>=1000) {
      if(latencyCount==60) {memmove(latencyHistory,latencyHistory+1,59*sizeof(uint16_t));latencyCount=59;}
      bool held=lanActive()?state.network.scanPaused:paused;
      bool fresh=sameNetwork && !held && (selected.method&HOST_PING) &&
        selected.lastPing!=hostLastSample && now-selected.lastPing<2000;
      latencyHistory[latencyCount++]=fresh?selected.latency:65535;
      if(fresh) {hostLastSample=selected.lastPing;bestLatency=std::min(bestLatency,selected.latency);}
      hostSampleAt=now;
    }
    return;
  }
  if(hunting && (int32_t(selected.lastSeen-huntStarted)>0 || int32_t(now-huntDeadline)>=0)) {
    bool found=int32_t(selected.lastSeen-huntStarted)>0;
    hunting=false;
    if(!selected.radio) {radioSetChannel(selected.channel);radioLockChannel(true);}
    pushEvent(found?"TRACK // REACQUIRED":"TRACK // HUNT TIMEOUT");
    Serial.printf("TRACK hunt done found=%d channel=%d\n",found,selected.channel);
  }
  tracker.update(selected.signal,selected.rssi,selected.packets,selected.lastSeen,now,paused);
}
void updateDiagnostics(uint32_t now) {
  if(previousListener!=state.listener) {
    previousListener=state.listener;
    pushEvent(state.listener==2?"RX // HELD":state.listener==3?"RX // NETWORK JOB":state.listener==1?"RX // BLE WINDOW":"RX // WLAN CH "+String(state.channel));
  }
  if(previousNetPhase!=state.network.phase) {
    previousNetPhase=state.network.phase;pushEvent(String("NET // ")+netPhase());
  }
  if(now-diagAt>=1500) {
    if(state.newWifi!=diagNewWifi || state.newBle!=diagNewBle) {
      diagNewWifi=state.newWifi;diagNewBle=state.newBle;
      pushEvent("ID // WLAN "+String(diagNewWifi)+" BLE "+String(diagNewBle));
    } else {
      char line[40];snprintf(line,sizeof(line),"RX // W:%08lX B:%08lX",state.wifiPackets,state.blePackets);pushEvent(line);
    }
    diagAt=now;
  }
}
void clearContacts() {
  radioClear();seenNewWifi=seenNewBle=seenNewNet=0;pendingRed=pendingBlue=pendingGreen=0;memset(activity,0,sizeof(activity));
}
void openRadarContact(const Contact &c) {
  if(c.radio==0 && c.kind==ACCESS_POINT) {radarAP=c;apDetail=true;}
  else openContact(c);
}
void tapRadarMarker(int x,int y,uint32_t now) {
  const RadarHit *best=nullptr;
  int nearest=145;
  for(int i=radarHitCount-1;i>=0;--i) {
    const auto &hit=radarHits[i];
    if(best && best->radio==CAMERA_HIT && hit.radio!=CAMERA_HIT) break;
    int dx=x-hit.x,dy=y-hit.y;
    int distance=dx*dx+dy*dy;
    if(distance<nearest) {best=&hit;nearest=distance;}
  }
  if(!best) return;
  if(best->radio==CAMERA_HIT) {
    const auto *mark=state.network.cameraMarks.find(best->id,best->ip,now);
    if(!mark) return;
    const char *name="";
    for(int i=0;i<state.count;++i) {
      const auto &host=state.contacts[i];
      if(host.radio==2 && host.ip==mark->ip && !memcmp(host.lanBssid,mark->bssid,6)) {name=host.name;break;}
    }
    radioPause(true);cameraDetailOpen(*mark,name);
    return;
  }
  for(int i=0;i<state.count;++i) {
    const auto &c=state.contacts[i];
    if(c.radio!=best->radio) continue;
    bool matching=c.radio==2?c.ip==best->ip && !memcmp(c.lanBssid,best->id,6):!memcmp(c.mac,best->id,6);
    if(matching && visible(c,now)) {openRadarContact(c);return;}
  }
}
void handleTap(int x,int y) {
  if(portScanVisible()) {
    uint8_t wlanBssid[6]={};
    if(portScanTap(state,x,y,wlanBssid)) {
      if(lanActive()) exitLan();
      enterLan(wlanBssid);
    }
    return;
  }
  if(radarDetailsActive()) {
    if(x>=245 && x<310 && y>=4 && y<34) closeRadarDetails();
    else if(x>=10 && x<310 && y>=212 && y<237) {
      if(apDetail) {apDetail=false;openContact(radarAP);}
      else cameraDetailRefresh();
    }
    return;
  }
  if(snapshotViewActive()) {
    snapshotViewTap(x,y);
    if(!snapshotViewActive()) radioPause(paused);
    return;
  }
  if(detail) {
    if(y<34 && x>=245) closeTracking();
    else if(selected.radio==2 && x>=228 && x<310 && y>=113 && y<134) portScanOpen(&selected);
    else if(y>=215) {
      if(x<101) {if(selected.radio!=2) tracker.zero();else if(lanContactLinked(selected)) networkTrack(selected.ip,selected.networkEpoch);}
      else if(x<210) startHunt();
      else if(lanActive()) networkPauseScan(!state.network.scanPaused);
      else {paused=!paused;radioPause(paused);}
    }
    return;
  }
  if(lanActive()) {
    const Contact *host=lanTap(state,x,y,millis());
    if(host) openContact(*host);
    if(!lanActive()) setMode(LISTEN_ALL);
    return;
  }
  if(toolsMenu) {
    if(x>=245 && x<310 && y>=4 && y<34) toolsMenu=false;
    else if(x>=10 && x<310) {
      if(y>=48 && y<90) {toolsMenu=false;diagnostics=true;diagnosticFromTools=true;}
      else if(y>=102 && y<144) portScanOpen();
      else if(y>=156 && y<198) portScanOpenInventory(state);
    }
    return;
  }
  if(y<33) {
    if(x>=182 && x<259) cycleMode();
    else if(x>=259) {paused=!paused;radioPause(paused);}
    return;
  }
  if(y>=215) {
    if(diagnostics) {
      if(x<78) {diagnostics=false;toolsMenu=diagnosticFromTools;}
      else if(x<159) {channelLock=!channelLock;radioLockChannel(channelLock);}
      else if(x<228) clearContacts();
      else {radioPause(true);snapshotViewOpen();}
    } else if(listView) {
      int indices[CONTACT_LIMIT],n=sortedContacts(indices,millis()),pages=std::max(1,(n+4)/5);
      if(x<52) page=(page+pages-1)%pages;
      else if(x<100) page=(page+1)%pages;
      else if(x<227) listView=false;
      else clearContacts();
    } else {
      if(x<101) listView=true;
      else if(x<210) toolsMenu=true;
      else clearContacts();
    }
    return;
  }
  if(diagnostics) return;
  uint32_t now=millis();
  if(listView && y>=38 && y<208) {
    int indices[CONTACT_LIMIT],n=sortedContacts(indices,now),i=page*5+(y-38)/34;
    if(i<n) openContact(state.contacts[indices[i]]);
  } else if(!listView && x<188 && y>=33) {
    tapRadarMarker(x,y,now);
  } else if(!listView && x>=188 && y>=33) {
    if(y>=163 && y<=203 && rotatingName[0]) {
      for(int i=0;i<state.count;++i) if(state.contacts[i].radio==rotatingRadio && visible(state.contacts[i],now) && !strcmp(state.contacts[i].name,rotatingName)) {
        openRadarContact(state.contacts[i]);return;
      }
    }
    listView=true;
  }
}
void saveDemoContext() {
  if(demoContextSaved) return;
  if(detail) closeTracking();
  demoContext={listenMode,paused,channelLock,state.channel};demoContextSaved=true;
}
void demoRadar() {
  if(detail) closeTracking();
  diagnostics=false;toolsMenu=false;listView=false;page=0;setMode(LISTEN_ALL);
  paused=false;channelLock=false;radioPause(false);radioLockChannel(false);
}
void stopDemo(uint32_t now) {
  if(demo.mode==DemoMode::MANUAL && !demoContextSaved) return;
  if(detail) closeTracking();
  demo.stop(now);diagnostics=false;toolsMenu=false;listView=false;
  if(demoContextSaved) {
    setMode(demoContext.mode);paused=demoContext.paused;channelLock=demoContext.locked;
    radioPause(paused);radioLockChannel(channelLock);radioSetChannel(demoContext.channel);
  }
  demoContextSaved=false;demoClickAt=0;
  pushEvent("DEMO // MANUAL CONTROL");Serial.println("DEMO stopped; manual radar restored");
}
void toggleActorDemo(uint32_t now) {
  if(lanActive()) return;
  if(demo.mode==DemoMode::ACTOR) {stopDemo(now);return;}
  saveDemoContext();demoRadar();demo.actor(now);demoPointerX=99;demoPointerY=118;
  demoClickAt=0;pushEvent("DEMO // OPERATOR ONLINE");Serial.println("DEMO actor started");
}
void cycleOperatingMode(uint32_t now) {
  if(lanActive()) return;
  if(demo.mode==DemoMode::MANUAL) saveDemoContext();
  DemoMode mode=demo.cycle(now);
  if(mode==DemoMode::MANUAL) stopDemo(now);
  else {
    demoRadar();demoPointerX=99;demoPointerY=118;demoClickAt=0;
    pushEvent(mode==DemoMode::AUTO?"MODE // AUTO HUNT":"MODE // DEMO ACTOR");
  }
  Serial.printf("MODE selected=%d\n",int(mode));
}
bool randomDemoTarget(uint32_t now,bool fromList) {
  int choices[CONTACT_LIMIT],count=0;
  if(fromList) {
    count=sortedContacts(choices,now);count=std::min(count,5);
    if(count) {
      demoListRow=std::min(demoListRow,count-1);
      openContact(state.contacts[choices[demoListRow]]);return true;
    }
  }
  for(int i=0;i<state.count;++i) if(now-state.contacts[i].lastSeen<10000) choices[count++]=i;
  if(!count) return false;
  openContact(state.contacts[choices[demo.random(0,count-1)]]);return true;
}
void actionPoint(DemoAction action,int &x,int &y) {
  x=154;y=227;
  switch(action) {
    case DemoAction::TOOLS:x=diagnostics?42:154;break;
    case DemoAction::DIAG:x=154;y=69;break;
    case DemoAction::LIST:x=54;break;
    case DemoAction::TARGET:x=112;y=52+demoListRow*34;break;
    case DemoAction::ZERO:x=54;break;
    case DemoAction::HUNT:x=154;break;
    case DemoAction::BACK:x=281;y=17;break;
    case DemoAction::CYCLE:x=207;y=15;break;
    case DemoAction::RADAR:x=toolsMenu?276:listView?185:99;y=toolsMenu?18:listView?227:118;break;
    default:x=99;y=118;break;
  }
}
void updateDemo(uint32_t now,bool blocked) {
  DemoAction action=demo.tick(now,blocked || calibrating || logoTap.active);
  if(action==DemoAction::NONE) return;
  if(demo.mode==DemoMode::ACTOR) {
    actionPoint(action,demoPointerX,demoPointerY);demoClickAt=now;
  }
  switch(action) {
    case DemoAction::AUTO_HUNT:
      demoRadar();
      if(randomDemoTarget(now,false)) {startHunt();Serial.println("AUTO hunting live target");}
      else {demo.noTarget(now);Serial.println("AUTO: no live target; retrying on radar");}
      break;
    case DemoAction::RADAR:
      if(demo.mode==DemoMode::AUTO) demoRadar();
      else {if(detail) closeTracking();diagnostics=false;toolsMenu=false;listView=false;}
      Serial.println("DEMO radar");break;
    case DemoAction::TOOLS:
      if(detail) closeTracking();
      diagnostics=false;toolsMenu=true;listView=false;
      break;
    case DemoAction::DIAG:
      if(detail) closeTracking();diagnostics=true;diagnosticFromTools=true;toolsMenu=false;listView=false;
      Serial.println("DEMO operator diagnostics");break;
    case DemoAction::LIST: {
      if(detail) closeTracking();diagnostics=false;listView=true;page=0;
      int indices[CONTACT_LIMIT],n=std::min(5,sortedContacts(indices,now));
      demoListRow=n?demo.random(0,n-1):0;
      Serial.println("DEMO operator list");break;
    }
    case DemoAction::TARGET:
      if(randomDemoTarget(now,true)) Serial.println("DEMO operator selected live target");
      else {demoRadar();Serial.println("DEMO operator: no live target");}
      break;
    case DemoAction::ZERO:if(detail) tracker.zero();Serial.println("DEMO operator zero");break;
    case DemoAction::HUNT:if(detail) startHunt();Serial.println("DEMO operator hunt");break;
    case DemoAction::BACK:if(detail) closeTracking();Serial.println("DEMO operator back to list");break;
    case DemoAction::CYCLE:if(detail) closeTracking();cycleMode();Serial.println("DEMO operator cycle");break;
    default:break;
  }
}
void paintDemoOverlay(uint32_t now) {
  if(calibrating || lanActive() || portScanVisible() || snapshotViewActive() || radarDetailsActive()) return;
  if(tileTop==0 && !radarPartialFrame) {
    int x=143;
    gradientRect(x-2,3,40,26,BG,BG);
    text(demo.mode==DemoMode::MANUAL?"MANUAL":demo.mode==DemoMode::ACTOR?"DEMO":"AUTO",x,9,1,demo.mode==DemoMode::ACTOR?AMBER:CYAN);
    text(demo.mode==DemoMode::MANUAL?"MODE":demo.mode==DemoMode::ACTOR?"ACTOR":"HUNT",x,19,1,MUTED);
    if(logoTap.active) canvas.drawRoundRect(7,1,127,29,3,CYAN);
  }
  if(demo.mode==DemoMode::ACTOR && !logoTap.active) {
    int tx,ty;actionPoint(demo.next(),tx,ty);
    int32_t remaining=int32_t(demo.due-now);
    float t=constrain(1.0f-float(remaining)/900.0f,0.0f,1.0f);t=t*t*(3-2*t);
    int x=lround(demoPointerX+(tx-demoPointerX)*t),y=lround(demoPointerY+(ty-demoPointerY)*t);
    canvas.drawCircle(x,y,5,ICE);canvas.fillCircle(x,y,1,WHITE);
    canvas.drawLine(x+4,y+4,x+8,y+8,CYAN);
    uint32_t age=now-demoClickAt;
    if(demoClickAt && age<1100) canvas.drawCircle(demoPointerX,demoPointerY,6+age/90,blend(BG,CYAN,1.0f-float(age)/1100));
  }
}
void updateLeds(uint32_t now) {
  if(state.newWifi>=seenNewWifi) pendingRed=std::min(4,pendingRed+int(state.newWifi-seenNewWifi));
  if(state.newBle>=seenNewBle) pendingBlue=std::min(4,pendingBlue+int(state.newBle-seenNewBle));
  if(state.newNet>=seenNewNet) pendingGreen=std::min(4,pendingGreen+int(state.newNet-seenNewNet));
  seenNewWifi=state.newWifi;seenNewBle=state.newBle;seenNewNet=state.newNet;
  if(now<ledAt) return;
  if(ledOn) {
    for(int pin:{22,17,16}) digitalWrite(pin,HIGH);
    ledOn=false;ledAt=now+75;
  } else {
    int *pending[3]={&pendingRed,&pendingBlue,&pendingGreen};const int pins[3]={22,17,16};
    for(int i=1;i<=3;++i) {
      int kind=(lastLedKind+i)%3;
      if(*pending[kind]>0) {--*pending[kind];digitalWrite(pins[kind],LOW);lastLedKind=kind;ledOn=true;ledAt=now+110;break;}
    }
  }
}
void dumpFrame() {
  Serial.println("FRAME320x240x16");
  capturingFrame=true;renderFrame(millis());Serial.flush();capturingFrame=false;
  Serial.println("\nFRAME_END");
}
void setup() {
  Serial.begin(115200);delay(250);
  Serial.printf("\n%s 2.16 / RF FIELD / Background scans for saved networks\n",APP_NAME);
  pinMode(0,INPUT_PULLUP);
  pinMode(21,INPUT_PULLUP);pinMode(27,INPUT_PULLUP);delay(5);
  int p21=digitalRead(21),p27=digitalRead(27);
  sharedTouch=p21 && !p27;backlightPin=sharedTouch?27:21;
  pinMode(21,INPUT);pinMode(27,INPUT);
  for(int pin:{4,22,16,17}) {pinMode(pin,OUTPUT);digitalWrite(pin,HIGH);}
  pinMode(backlightPin,OUTPUT);digitalWrite(backlightPin,LOW);
  display.init();display.setRotation(1);
  canvas.setColorDepth(16);
  if(!canvas.createSprite(320,TILE_HEIGHT)) {Serial.println("FATAL framebuffer");for(;;) delay(1000);}
  display.writecommand(0x01);delay(150);display.writecommand(0x11);delay(120);
  display.writecommand(0x3A);display.writedata(0x55);display.writecommand(0x13);display.writecommand(0x29);delay(20);
  prefs.begin("esper",false);if(prefs.isKey("cal")) prefs.getBytes("cal",&cal,sizeof(cal));
  displayFlipped=prefs.getBool("flip180",false);
  display.setRotation(displayFlipped?3:1);display.invertDisplay(sharedTouch);display.fillScreen(BG);digitalWrite(backlightPin,HIGH);
  if(sharedTouch) touch.begin(display.getSPIinstance());
  else {touchBus.begin(25,39,32,33);touch.begin(touchBus);}
  touch.setRotation(1);
  if(!radioBegin()) {
    canvas.fillSprite(BG);text("Radio initialization failed",12,100,2,RED);presentTile();
    Serial.println("FATAL radio initialization");for(;;) delay(1000);
  }
  sdStorageStart(sharedTouch);
  demo.begin(millis(),esp_random());
  pushEvent("BOOT // PASSIVE PIPE ONLINE");
  Serial.printf("READY BL=%d touch=%s calibration=%s heap=%u\n",backlightPin,sharedTouch?"shared":"dedicated",cal.magic==0x45535033?"saved":"needed",ESP.getFreeHeap());
  if(cal.magic!=0x45535033) beginCalibration();
}
void loop() {
  uint32_t now=millis();
  radioSnapshot(state);
  lanUpdate(state.network);
  portScanUpdate(state,now);
  snapshotViewUpdate();
  cameraDetailUpdate(state.network);
  if(lanActive() && detail && !lanShowingHosts()) closeTracking();
  updateLeds(now);updateTracking(now);updateDiagnostics(now);
  while(Serial.available()) {
    char c=Serial.read();
    if(portScanVisible()) {
      if(c=='x') portScanClose();
      if(c=='c') beginCalibration();
      if(c=='d') lastLog=0;
      if(c=='v') dumpFrame();
      continue;
    }
    if(radarDetailsActive()) {
      if(c=='x') closeRadarDetails();
      if(c=='d') lastLog=0;
      continue;
    }
    if(snapshotViewActive()) {
      if(c=='x') {snapshotViewClose();radioPause(paused);}
      if(c=='d') lastLog=0;
      continue;
    }
    if(c!='d' && c!='v' && c!='j' && c!='k' && c!='m' && c!='\n' && c!='\r') {
      stopDemo(now);demo.activity(now);
    }
    if(c=='m') cycleOperatingMode(now);
    if(c=='j') toggleActorDemo(now);
    if(c=='k') {stopDemo(now);demo.activity(now);}
    if(c=='e') {networkEnable(!state.network.enabled);}
    if(c=='s') {networkRescan();}
    if(c=='f') enterLan();
    if(c=='a' || c=='w' || c=='b' || c=='x') exitLan();
    if(lanActive() && (c=='g' || c=='t' || c=='u' || c=='y' || c=='p' || c=='n')) continue;
    if(c=='g') {if(detail) closeTracking();diagnostics=true;diagnosticFromTools=false;toolsMenu=false;listView=false;}
    if(c=='x') {if(detail) closeTracking();diagnostics=false;toolsMenu=false;listView=false;}
    if(c=='t' || c=='u' || c=='y') {
      int best=-1;
      for(int i=0;i<state.count;++i) if(now-state.contacts[i].lastSeen<uint32_t(c=='y'?150000:10000) && (c=='y'?state.contacts[i].radio==2 && state.contacts[i].networkEpoch==state.network.epoch:c=='u'?state.contacts[i].radio==1:state.contacts[i].radio==0))
        if(best<0 || state.contacts[i].signal>state.contacts[best].signal) best=i;
      if(best>=0) openContact(state.contacts[best]);
    }
    if(c=='h') startHunt();if(c=='z' && detail) tracker.zero();
    if(c=='n' && !detail) cycleMode();
    if(c=='a') setMode(LISTEN_ALL);if(c=='w') setMode(LISTEN_WIFI);if(c=='b') setMode(LISTEN_BLE);
    if(c=='p') {paused=!paused;radioPause(paused);}
    if(c=='c') beginCalibration();if(c=='r') clearContacts();
    if(c=='v' && !lanPrivateScreen()) dumpFrame();
    if(c=='l') {pendingRed=2;pendingBlue=2;pendingGreen=2;}
    if(c=='d') lastLog=0;
  }
  if(!digitalRead(0)) {
    if(!bootPressed) bootPressed=now;
    if(now-bootPressed>=2000 && !bootHandled) {bootHandled=true;beginCalibration();}
  } else if(bootPressed) {
    uint32_t heldFor=now-bootPressed;
    if(!bootHandled && !calibrating && heldFor>=40 && heldFor<2000) flipDisplay(now);
    bootPressed=0;bootHandled=false;
  }
  bool pressed=digitalRead(36)==LOW && touch.touched();
  TS_Point point{};
  int touchX=-1,touchY=-1;
  if(pressed) {
    point=touch.getPoint();
    if(point.z>300) {
      demo.activity(now);
      touchX=orientCoordinate(lround(cal.ax*point.x+cal.bx*point.y+cal.cx),SCREEN_WIDTH);
      touchY=orientCoordinate(lround(cal.ay*point.x+cal.by*point.y+cal.cy),SCREEN_HEIGHT);
    }
  }
  bool logoZone=!calibrating && !lanActive() && !toolsMenu && !portScanVisible() && !snapshotViewActive() &&
    !radarDetailsActive() && touchY>=0 && touchY<33 && touchX>=7 && touchX<=135;
  TapEvent tap=logoTap.update(pressed && point.z>300,logoZone,now);
  if(tap==TapEvent::TAPPED) {cycleOperatingMode(now);touchHeld=true;lastTouch=now;}
  if(tap==TapEvent::CANCELLED) {demo.activity(now);touchHeld=true;lastTouch=now;}
  if(logoTap.active) {touchHeld=true;lastTouch=now;}
  if(!pressed && !logoTap.active) touchHeld=false;
  if(pressed && point.z>300 && !logoTap.active && !touchHeld && now-lastTouch>250) {
    TS_Point p=point;touchHeld=true;lastTouch=now;
    if(!calibrating && demo.mode!=DemoMode::MANUAL) stopDemo(now);
    else if(calibrating) {
      int xs[9],ys[9],n=0;
      for(int i=0;i<9;++i) {
        delay(12);if(digitalRead(36)!=LOW) break;
        TS_Point sample=touch.getPoint();
        if(sample.z>300 && sample.x>80 && sample.x<4015 && sample.y>80 && sample.y<4015) {xs[n]=sample.x;ys[n]=sample.y;++n;}
      }
      if(n<5) return;
      std::sort(xs,xs+n);std::sort(ys,ys+n);
      if(xs[n-1]-xs[0]>350 || ys[n-1]-ys[0]>350) return;
      p.x=xs[n/2];p.y=ys[n/2];calPoints[calStep++]=p;
      Serial.printf("CAL point %d: %d,%d\n",calStep,p.x,p.y);
      if(calStep==3) {if(finishCalibration()) calibrating=false;else calStep=0;}
      if(calibrating) paintCalibration();
    } else if(touchX>=0 && touchX<320 && touchY>=0 && touchY<240) handleTap(touchX,touchY);
  }
  // Let association and an in-progress LAN pass finish before automatic demos
  // select another radio/target. Physical touch still takes control immediately.
  updateDemo(now,pressed || logoTap.active || state.network.busy || lanActive() || portScanVisible() ||
    snapshotViewActive() || radarDetailsActive());
  if(now-activityAt>=250) {
    memmove(activity,activity+1,31*sizeof(uint16_t));
    activity[31]=std::min(uint32_t(65535),state.rateWifi+state.rateBle);activityAt=now;
  }
  if(!calibrating && now-lastPaint>=(radarVisible()?RADAR_FRAME_MS:70) && lanNeedsPaint() && snapshotViewNeedsPaint() && cameraDetailNeedsPaint()) {
    renderFrame(now);++frameCounter;
    if(now-frameAt>=1000) {frameRate=frameCounter*1000/(now-frameAt);frameCounter=0;frameAt=now;}
    lastPaint=now;
  }
  if(now-lastLog>=5000) {
    int w=0,b=0,n=0,clients=0;
    for(int i=0;i<state.count;++i) {
      const auto &c=state.contacts[i];
      if(c.radio==2) ++n;
      else if(now-c.lastSeen<30000) {
        if(c.radio==1) ++b;else {++w;if(c.kind==CLIENT) ++clients;}
      }
    }
    Serial.printf("RF W=%d clients=%d B=%d N=%d wifi_frames=%u ble_adv=%u newW=%u newB=%u rx=%u/s ch=%d listener=%d drop=%u errors=%u heap=%u largest=%u fps=%u\n",
      w,clients,b,n,state.wifiPackets,state.blePackets,state.newWifi,state.newBle,state.rateWifi+state.rateBle,state.channel,state.listener,state.dropped,state.errors,ESP.getFreeHeap(),ESP.getMaxAllocHeap(),frameRate);
    Serial.printf("NET phase=%d connected=%d hosts=%d progress=%d/%d probes=%u replies=%u failures=%u manual=%d ap_count=%d paused=%d error=%d\n",state.network.phase,state.network.connected,state.network.hosts,state.network.tested,state.network.total,state.network.probes,state.network.replies,state.network.failures,state.network.manual,state.network.apCount,state.network.scanPaused,state.network.error);
    const auto &ports=state.network.portScan;
    if(ports.id) Serial.printf("PORT phase=%u tested=%u/%u open=%u detail_limit=%u\n",
      unsigned(ports.phase),ports.tested,ports.total,ports.open,ports.detailLimit);
    SdStatus sd=sdStorageStatus();
    Serial.printf("SD phase=%u networks=%lu hosts=%lu logins=%u dropped=%lu errors=%lu saved_scan=%u cameras=%u images=%lu\n",
      unsigned(sd.phase),static_cast<unsigned long>(sd.networks),static_cast<unsigned long>(sd.hosts),unsigned(sd.logins),
      static_cast<unsigned long>(sd.dropped),static_cast<unsigned long>(sd.errors),unsigned(state.network.savedAutomatic),
      unsigned(sd.cameras),static_cast<unsigned long>(sd.images));
    Serial.printf("CAM phase=%u rounds=%lu candidates=%u c200=%u endpoints=%u checks=%lu jpeg=%lu\n",
      unsigned(state.network.camera.phase),static_cast<unsigned long>(state.network.cameraDiscoveryPasses),
      unsigned(state.network.cameraCandidates),unsigned(state.network.cameraNamed),unsigned(state.network.cameraProfiles),
      static_cast<unsigned long>(state.network.cameraChecks),static_cast<unsigned long>(state.network.cameraSuccesses));
    Serial.printf("DEMO state=%d quiet_ms=%u logo=%d\n",int(demo.mode),now-demo.lastActivity,logoTap.active);
    if(detail) Serial.printf("TRACK live radio=%d channel=%d age=%u samples=%d trend=%.1f rate=%u hunting=%d held=%d\n",
      selected.radio,selected.channel,now-selected.lastSeen,tracker.count,tracker.trend(),tracker.rate,hunting,paused);
    lastLog=now;
  }
  delay(3);
}
