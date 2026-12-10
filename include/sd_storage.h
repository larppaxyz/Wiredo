#pragma once
#include "sd_records.h"
#include "camera.h"
#include "port_scan.h"

enum SdPhase : uint8_t { SD_OFF,SD_MOUNTING,SD_READY,SD_RETRY };
struct SdStatus {
  uint32_t networks=0,hosts=0,dropped=0,errors=0,images=0;
  uint8_t phase=SD_OFF,logins=0,cameras=0;
};
void sdStorageStart(bool supported);
SdStatus sdStorageStatus();
// Invoked by the radio worker. These never wait for the card.
void sdObserveWifi(const uint8_t *bssid,const uint8_t *ssid,uint8_t length,uint8_t channel,int8_t rssi);
void sdObserveHost(const uint8_t *bssid,uint32_t epoch,uint32_t ip,const uint8_t *mac);
enum class PortLogEvent : uint8_t { Begin, Finding, HostEnd, End };
enum class PortLogStatus : uint8_t { Unavailable, Writing, Saved, Error };
struct PortLogRow {
  uint32_t id=0;
  portScan::Target target;
  PortLogEvent event=PortLogEvent::Begin;
  portScan::Mode mode=portScan::Mode::Quick;
  portScan::Phase phase=portScan::Phase::Idle;
  uint32_t tested=0,total=0,open=0;
  portScan::Match match;
  char label[SD_PORT_LABEL_SIZE]={};
};
bool sdBeginPortLog(const PortLogRow &row);
void sdAppendPortLog(const PortLogRow &row);
bool sdPortLogHasRoom();
PortLogStatus sdPortLogStatus(uint32_t id);
void sdPortLogName(uint32_t id,char (&name)[SD_PORT_NAME_SIZE]);
bool sdLookupLogin(const uint8_t *bssid,char (&passkey)[WLAN_PASSKEY_MAX+1]);
void sdRememberLogin(const uint8_t *bssid,const char *passkey);
bool sdCameraProfile(const uint8_t *bssid,int index,SavedCamera &profile);
bool sdCameraProfileFor(const uint8_t *bssid,uint32_t cameraIp,SavedCamera &profile);
void sdObserveCamera(const uint8_t *bssid,uint32_t ip,uint8_t sources);
enum SdArchive : uint8_t { SD_ARCHIVE_NONE,SD_ARCHIVE_PENDING,SD_ARCHIVE_SAVED,SD_ARCHIVE_LOGGED,
  SD_ARCHIVE_IMAGE_ONLY,SD_ARCHIVE_ERROR };
bool sdRecordCameraCheck(const uint8_t *bssid,const CameraState &camera,const char *label,bool automatic,CameraImage *image);
bool sdCameraBusy();
SdArchive sdCameraArchive(uint32_t operation);
constexpr int RECENT_SNAPSHOT_LIMIT=4;
struct RecentSnapshot {
  char file[40]={},label[17]={},address[16]={};
};
int sdRecentSnapshots(RecentSnapshot (&list)[RECENT_SNAPSHOT_LIMIT]);
enum SnapshotRead : uint8_t { SNAP_READ_IDLE,SNAP_READ_PENDING,SNAP_READ_READY,SNAP_READ_ERROR,SNAP_READ_MISSING };
void sdSnapshotReview(bool open);
bool sdSnapshotReviewing();
uint32_t sdReadSnapshot(const char *file);
uint32_t sdReadLatestCameraSnapshot(const uint8_t *bssid,uint32_t cameraIp);
SnapshotRead sdSnapshotReadState(uint32_t operation);
CameraImage *sdTakeSnapshot(uint32_t operation);
