#include "camera_detail.h"
#include "camera_preview.h"
#include "sd_storage.h"
#include "ui_theme.h"

namespace {
enum class Refresh { IDLE, FIND_AP, JOIN, FETCH };
Refresh stage=Refresh::IDLE;
CameraMark marker;
CameraImage *photo=nullptr;
char title[33]={};
bool active=false,dirty=false,canRefresh=false;
uint32_t request=0,fetch=0,readOperation=0;
const char *message="";
const char *photoMessage="";
uint16_t messageColor=MUTED;

void showStatus(const char *label,uint16_t color=MUTED) {
  message=label;messageColor=color;dirty=true;
}
void clearPhoto() {
  if(photo) photo->release();
  photo=nullptr;photoMessage="";readOperation=0;dirty=true;
}
void readPhoto() {
  readOperation=sdReadLatestCameraSnapshot(marker.bssid,marker.ip);
  photoMessage=readOperation?"Reading last saved snapshot...":"SD card unavailable";
  dirty=true;
}
void finishRefresh(const char *label,uint16_t color) {
  if(request) networkLeave();
  request=fetch=0;stage=Refresh::IDLE;
  showStatus(label,color);
  if(!photo) readPhoto();
}
bool loadProfile(SavedCamera &profile) {
  return sdCameraProfileFor(marker.bssid,marker.ip,profile);
}
String detection() {
  String methods;
  if(marker.sources&CAM_HOSTNAME) methods+="C200 hostname  ";
  if(marker.sources&CAM_ONVIF) methods+="ONVIF  ";
  if(marker.sources&CAM_SSDP) methods+="SSDP  ";
  if(marker.sources&CAM_RTSP) methods+="RTSP  ";
  if(marker.sources&CAM_CONFIGURED) methods+="Enrolled";
  return methods.length()?methods:String("LAN discovery");
}
}

bool cameraDetailActive() {return active;}
bool cameraDetailNeedsPaint() {return !active || dirty;}

void cameraDetailOpen(const CameraMark &mark,const char *name) {
  marker=mark;active=true;
  SavedCamera profile;
  canRefresh=loadProfile(profile);
  snprintf(title,sizeof(title),"%s",name[0]?name:profile.label[0]?profile.label:"Camera");
  erasePasskey(profile.url.path,sizeof(profile.url.path));
  sdSnapshotReview(true);
  readPhoto();
  showStatus(canRefresh?"Snapshot URL enrolled":"No saved snapshot URL",canRefresh?CYAN:AMBER);
}

void cameraDetailClose() {
  if(request) networkLeave();
  clearPhoto();sdSnapshotReview(false);
  request=fetch=0;stage=Refresh::IDLE;active=false;
}

void cameraDetailRefresh() {
  if(!active || stage!=Refresh::IDLE || !canRefresh) return;
  char passkey[WLAN_PASSKEY_MAX+1]={};
  bool hasLogin=sdLookupLogin(marker.bssid,passkey);
  erasePasskey(passkey,sizeof(passkey));
  if(!hasLogin) {showStatus("No saved WLAN login for this AP",AMBER);return;}
  request=networkPickAP(marker.bssid);
  if(!request) {showStatus("Could not start AP scan",AMBER);return;}
  clearPhoto();sdSnapshotReview(false);sdSnapshotReview(true);
  stage=Refresh::FIND_AP;showStatus("Finding the camera's access point...",CYAN);
}

void cameraDetailUpdate(const NetworkState &net) {
  if(!active) return;
  if(readOperation) {
    SnapshotRead status=sdSnapshotReadState(readOperation);
    if(status==SNAP_READ_PENDING) return;
    if(status==SNAP_READ_READY) photo=sdTakeSnapshot(readOperation);
    readOperation=0;dirty=true;
    photoMessage=status==SNAP_READ_MISSING?"No saved snapshot":"Could not read saved snapshot";
  }
  if(stage==Refresh::IDLE || net.request!=request) return;
  if(net.phase==NET_FAILED) {
    finishRefresh(net.error==NET_AUTH_ERROR?"WLAN authentication failed":net.error==NET_DHCP_TIMEOUT?"DHCP timed out":
      net.error==NET_LINK_LOST?"WLAN link lost":"Access point connection failed",AMBER);
    return;
  }
  if(stage==Refresh::FIND_AP && net.phase==NET_AP_LIST) {
    const AccessPoint *ap=nullptr;
    for(int i=0;i<net.apCount;++i) if(!memcmp(net.aps[i].bssid,marker.bssid,6)) {ap=&net.aps[i];break;}
    if(!ap) {finishRefresh("Camera access point is out of range",AMBER);return;}
    if(ap->security!=AP_WPA2 && ap->security!=AP_WPA_WPA2 && ap->security!=AP_WPA2_WPA3) {
      finishRefresh("Camera access point needs WPA2",AMBER);return;
    }
    char passkey[WLAN_PASSKEY_MAX+1]={};
    uint32_t join=0;
    if(sdLookupLogin(marker.bssid,passkey)) {
      AccessPoint pinned=*ap;pinned.security=AP_WPA2;
      join=networkJoinAP(pinned,passkey,false);
    }
    erasePasskey(passkey,sizeof(passkey));
    if(!join) {finishRefresh("Could not start saved WLAN login",AMBER);return;}
    request=join;stage=Refresh::JOIN;showStatus("Connecting to saved access point...",CYAN);
  } else if(stage==Refresh::JOIN && net.connected) {
    SavedCamera profile;
    bool valid=!memcmp(net.bssid,marker.bssid,6) && loadProfile(profile) &&
      cameraPeer(marker.ip,net.ip,net.mask) && cameraPeer(profile.url.ip,net.ip,net.mask);
    if(valid) fetch=cameraFetch(net.epoch,profile.url,marker.ip);
    erasePasskey(profile.url.path,sizeof(profile.url.path));
    if(!fetch) {finishRefresh(valid?"Could not start snapshot request":"Snapshot endpoint is unavailable on this LAN",AMBER);return;}
    stage=Refresh::FETCH;showStatus("Fetching JPEG...",CYAN);
  } else if(stage==Refresh::FETCH && net.camera.operation==fetch) {
    if(net.camera.phase==CAM_IMAGE) {
      photo=cameraTakeImage(fetch);
      finishRefresh(photo?"New snapshot received":"Snapshot preview unavailable",photo?GREEN:AMBER);
    } else if(net.camera.phase==CAM_ERROR) {
      finishRefresh(net.camera.httpStatus==401 || net.camera.httpStatus==403?"Snapshot access denied":
        net.camera.error==CAM_TIMEOUT?"Snapshot request timed out":"Snapshot request failed",AMBER);
    }
  }
}

void cameraDetailPaint(int tileTop,int tileHeight) {
  clearScene();
  text("RADAR / CAMERA",10,3,4,ICE);
  button(245,4,65,30,"BACK");
  canvas.drawFastHLine(10,36,300,GRID);
  String identity=String(title)+"  "+ipText(marker.ip);
  text(fit(identity.c_str(),296),12,39,2,ICE);
  text(fit((macText(marker.bssid)+"  "+detection()).c_str(),296,1),12,57,1,MUTED);
  if(photo && !paintCameraJpeg(*photo,tileTop,tileHeight,70,127)) {
    clearPhoto();photoMessage="Snapshot cannot be displayed";
  }
  if(!photo && stage==Refresh::IDLE) text(photoMessage,12,111,2,MUTED);
  text(fit(message,296,1),12,198,1,messageColor);
  button(10,212,300,25,"REFRESH SNAPSHOT",canRefresh && stage==Refresh::IDLE,
    canRefresh && stage==Refresh::IDLE?CYAN:MUTED);
  if(tileTop+tileHeight>=240) dirty=false;
  presentTile();
}
