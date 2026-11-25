#include "snapshot_view.h"
#include "camera_preview.h"
#include "sd_storage.h"
#include "ui_theme.h"

namespace {
bool active=false,showing=false,painted=false,decodeError=false;
uint32_t operation=0;
RecentSnapshot rows[RECENT_SNAPSHOT_LIMIT],selected;
int count=0;
CameraImage *image=nullptr;
SnapshotRead readState=SNAP_READ_IDLE;

void clearPhoto() {
  if(image) image->release();
  image=nullptr;painted=decodeError=false;showing=false;
  operation=0;readState=SNAP_READ_IDLE;
}
void paintList() {
  SdStatus storage=sdStorageStatus();
  text(String(storage.images)+" saved  /  "+String(count)+" recent",12,42,2,CYAN);
  if(!count) text(storage.phase==SD_READY?"No archived snapshots":"SD card unavailable",12,88,2,MUTED);
  for(int i=0;i<count;++i) {
    int y=67+34*i;
    gradientRect(10,y,300,30,PANEL,DARK);
    text(fit((String(rows[i].label)+"  "+rows[i].address).c_str(),280),17,y+1,2,ICE);
    text(rows[i].file+8,17,y+20,1,MUTED);
  }
}
void paintPhoto(int tileTop,int tileHeight) {
  if(image && !paintCameraJpeg(*image,tileTop,tileHeight)) {
    image->release();image=nullptr;decodeError=true;
  }
  if(image && tileTop+tileHeight>=240) painted=true;
  if(!image) text(decodeError?"Snapshot cannot be displayed":readState==SNAP_READ_ERROR?"Could not read snapshot":"Reading SD card...",
    12,113,2,decodeError || readState==SNAP_READ_ERROR?AMBER:CYAN);
  text(fit((String(selected.label)+"  "+selected.address).c_str(),294,1),12,196,1,MUTED);
}
}

bool snapshotViewActive() {return active;}
bool snapshotViewNeedsPaint() {return !showing || !painted;}
void snapshotViewOpen() {active=true;sdSnapshotReview(true);}
void snapshotViewClose() {
  clearPhoto();sdSnapshotReview(false);active=false;
}
void snapshotViewUpdate() {
  if(!active || !showing || readState!=SNAP_READ_PENDING) return;
  readState=sdSnapshotReadState(operation);
  if(readState==SNAP_READ_READY) {
    image=sdTakeSnapshot(operation);
    if(!image) readState=SNAP_READ_ERROR;
  }
}
void snapshotViewPaint(int tileTop,int tileHeight) {
  clearScene();
  text(showing?"SD / SNAPSHOT":"SD / RECENT",10,3,4,ICE);
  button(245,4,65,30,"BACK");
  canvas.drawFastHLine(10,36,300,GRID);
  if(showing) paintPhoto(tileTop,tileHeight);
  else {if(!tileTop) count=sdRecentSnapshots(rows);paintList();}
  presentTile();
}
void snapshotViewTap(int x,int y) {
  if(x>=245 && y<34) {
    if(showing) {
      clearPhoto();sdSnapshotReview(false);sdSnapshotReview(true);
    } else snapshotViewClose();
    return;
  }
  if(showing || x<10 || x>=310 || y<67 || y>=67+34*count || (y-67)%34>=30) return;
  selected=rows[(y-67)/34];
  operation=sdReadSnapshot(selected.file);
  readState=operation?SNAP_READ_PENDING:SNAP_READ_ERROR;
  showing=true;
}
