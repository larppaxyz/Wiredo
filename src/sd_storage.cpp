#include "sd_storage.h"
#include "mac_vendor.h"
#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <esp_timer.h>
#include <atomic>
#include <errno.h>
#include <fcntl.h>
#include <new>
#include <sys/stat.h>
#include <unistd.h>

namespace {
constexpr int SD_CS=5,SD_SCK=18,SD_MISO=19,SD_MOSI=23;
constexpr const char *MOUNT="/sd";
constexpr const char *WIFI_FILE="/sd/wifi-networks.csv",*HOST_FILE="/sd/lan-hosts.csv",*LOGIN_FILE="/sd/wifi-logins.csv";
constexpr const char *WIFI_HEADER="boot_id,uptime_ms,bssid,channel,rssi_dbm,ssid,ssid_hex\n";
constexpr const char *HOST_HEADER="boot_id,uptime_ms,bssid,network_epoch,host_ip,method,host_mac\n";
constexpr const char *LOGIN_HEADER="bssid,passkey\n";
constexpr const char *CAMERA_FILE="/sd/camera-checks.csv",*FOUND_FILE="/sd/cameras-found.csv",*CHECK_FILE="/sd/camera-check-log.csv";
constexpr const char *CAMERA_HEADER="bssid,label,snapshot_url\n";
constexpr const char *FOUND_HEADER="boot_id,uptime_ms,bssid,ip,onvif,ssdp,rtsp_service,configured\n";
constexpr const char *CHECK_HEADER="boot_id,uptime_ms,bssid,label,ip,mode,result,http_status,bytes,file\n";
constexpr const char *PORT_HEADER="boot_id,uptime_ms,scan_id,bssid,network_epoch,mode,event,host_ip,port,service,result,tested,total,open\n";
enum RecordKind : uint8_t { WIFI_RECORD,HOST_RECORD,CAMERA_RECORD };
struct Observation {
  uint64_t at;
  uint8_t bssid[6];
  RecordKind kind;
  union {
    struct {uint8_t ssid[32],length,channel;int8_t rssi;} wifi;
    struct {uint32_t epoch,ip;uint8_t mac[6];bool arp;} lan;
    struct {uint32_t ip;uint8_t sources;} camera;
  };
};
QueueHandle_t events;
QueueHandle_t portRows;
SemaphoreHandle_t loginLock;
struct PortLogReceipt {
  uint32_t id=0;
  PortLogStatus status=PortLogStatus::Unavailable;
  char name[SD_PORT_NAME_SIZE]={};
};
PortLogReceipt portReceipts[4];
struct PortLogFile {uint32_t id=0;char name[SD_PORT_NAME_SIZE]={};};
std::atomic<bool> started{false};
std::atomic<uint8_t> phase{SD_OFF},loginCount{0};
std::atomic<uint32_t> networks{0},hosts{0},dropped{0},errors{0};
std::atomic<uint32_t> images{0};
std::atomic<bool> archiveBusy{false};
SavedCamera cameras[SD_CAMERA_LIMIT];
std::atomic<uint8_t> cameraCount{0};
struct ArchiveJob {
  uint64_t at;
  uint32_t operation,ip;
  uint8_t bssid[6],error;
  uint16_t httpStatus;
  bool automatic;
  char label[17];
  CameraImage *image;
};
ArchiveJob queuedArchive{};
bool archiveQueued=false;
uint32_t archiveOperation=0;
SdArchive archiveStatus=SD_ARCHIVE_NONE;
RecentSnapshot recent[RECENT_SNAPSHOT_LIMIT];
int recentCount=0;
std::atomic<bool> reviewing{false};
uint32_t readOperation=0;
SnapshotRead readState=SNAP_READ_IDLE;
char queuedFile[40]={};
uint32_t queuedCameraIp=0;
uint8_t queuedCameraBssid[6]={};
CameraImage *readImage=nullptr;
SavedLogin saved[SD_LOGIN_LIMIT]={},pendingLogin{};
bool savePending=false;
uint64_t observed[192]={};
size_t nextObserved=0;
uint32_t bootId=0;

bool writeAll(int file,const char *bytes,size_t length) {
  while(length) {
    ssize_t count=write(file,bytes,length);
    if(count<=0) return false;
    length-=count;bytes+=count;
  }
  return true;
}
bool appendRow(const char *path,const char *header,const char *row,size_t length) {
  int file=open(path,O_CREAT|O_RDWR|O_APPEND,0666);
  if(file<0) return false;
  off_t end=lseek(file,0,SEEK_END);
  bool ok=end>=0;
  if(ok && end==0) ok=writeAll(file,header,strlen(header));
  if(ok && end>0 && length) {
    char last=0;
    ok=lseek(file,end-1,SEEK_SET)>=0 && read(file,&last,1)==1;
    if(ok && last!='\n') ok=writeAll(file,"\n",1);
  }
  if(ok && length) ok=writeAll(file,row,length);
  if(ok && (!end || length)) ok=fsync(file)==0;
  int result=close(file);
  return ok && result==0;
}

void setPortReceipt(uint32_t id,PortLogStatus status,bool replace=false,const char *name=nullptr) {
  xSemaphoreTake(loginLock,portMAX_DELAY);
  PortLogReceipt &receipt=portReceipts[id%4];
  if(replace) receipt={};
  if(replace || receipt.id==id) {
    receipt.id=id;receipt.status=status;
    if(name) snprintf(receipt.name,sizeof(receipt.name),"%s",name);
  }
  xSemaphoreGive(loginLock);
}

const char *portResult(portScan::Phase result) {
  using portScan::Phase;
  switch(result) {
    case Phase::Complete:return "complete";
    case Phase::Stopped:return "stopped";
    case Phase::LinkLost:return "link_lost";
    case Phase::Unavailable:return "unavailable";
    case Phase::ResourceError:return "resource_error";
    default:return "";
  }
}

bool writePortLog(const PortLogRow &record,PortLogFile &current) {
  const char *event=record.event==PortLogEvent::Begin?"start":record.event==PortLogEvent::Finding?"open":
    record.event==PortLogEvent::HostEnd?"host_end":"end";
  const char *mode=record.mode==portScan::Mode::Full?"full":record.mode==portScan::Mode::Inventory?"inventory":"quick";
  const auto &target=record.target;
  const uint8_t *b=target.bssid;
  char ip[16]={},port[6]={},row[196];
  if(target.ip) snprintf(ip,sizeof(ip),"%u.%u.%u.%u",unsigned(target.ip>>24),unsigned(target.ip>>16&255),
    unsigned(target.ip>>8&255),unsigned(target.ip&255));
  if(record.match.port) snprintf(port,sizeof(port),"%u",unsigned(record.match.port));
  const uint64_t uptime=esp_timer_get_time()/1000;
  int length=snprintf(row,sizeof(row),"%08lX,%llu,%lu,%02X:%02X:%02X:%02X:%02X:%02X,%lu,%s,%s,%s,%s,%s,%s,%lu,%lu,%lu\n",
    static_cast<unsigned long>(bootId),static_cast<unsigned long long>(uptime),
    static_cast<unsigned long>(record.id),b[0],b[1],b[2],b[3],b[4],b[5],static_cast<unsigned long>(target.epoch),
    mode,event,ip,port,record.match.port?portScan::serviceName(record.match.service):"",portResult(record.phase),
    static_cast<unsigned long>(record.tested),static_cast<unsigned long>(record.total),static_cast<unsigned long>(record.open));
  if(length<=0 || size_t(length)>=sizeof(row)) return false;
  char path[SD_PORT_NAME_SIZE+5];
  int file=-1;
  if(record.event==PortLogEvent::Begin) {
    current={};
    for(unsigned collision=0;collision<100;++collision) {
      formatPortLogName(current.name,record.mode==portScan::Mode::Inventory,record.label,target.ip,uptime,
                        bootId,record.id,collision);
      snprintf(path,sizeof(path),"%s/%s",MOUNT,current.name);
      file=open(path,O_WRONLY|O_CREAT|O_EXCL,0666);
      if(file>=0 || errno!=EEXIST) break;
    }
  } else {
    if(current.id!=record.id) return false;
    snprintf(path,sizeof(path),"%s/%s",MOUNT,current.name);
    file=open(path,O_WRONLY|O_APPEND);
  }
  if(file<0) return false;
  const bool begin=record.event==PortLogEvent::Begin;
  bool ok=(!begin || writeAll(file,PORT_HEADER,strlen(PORT_HEADER))) && writeAll(file,row,length) && fsync(file)==0;
  if(close(file)!=0) ok=false;
  if(ok && begin) {
    current.id=record.id;
    setPortReceipt(record.id,PortLogStatus::Writing,false,current.name);
  }
  return ok;
}
bool appendObservation(const Observation &record) {
  char row[224];
  if(record.kind==WIFI_RECORD) {
    size_t length=formatWifiRow(row,sizeof(row),bootId,record.at,record.bssid,record.wifi.ssid,
      record.wifi.length,record.wifi.channel,record.wifi.rssi);
    if(!length || !appendRow(WIFI_FILE,WIFI_HEADER,row,length)) return false;
    ++networks;
    return true;
  }
  const auto *b=record.bssid;
  if(record.kind==CAMERA_RECORD) {
    uint32_t ip=record.camera.ip;
    uint8_t source=record.camera.sources;
    int length=snprintf(row,sizeof(row),"%08lX,%llu,%02X:%02X:%02X:%02X:%02X:%02X,%u.%u.%u.%u,%u,%u,%u,%u\n",
      static_cast<unsigned long>(bootId),static_cast<unsigned long long>(record.at),b[0],b[1],b[2],b[3],b[4],b[5],
      unsigned(ip>>24),unsigned(ip>>16&255),unsigned(ip>>8&255),unsigned(ip&255),
      unsigned(bool(source&CAM_ONVIF)),unsigned(bool(source&CAM_SSDP)),unsigned(bool(source&CAM_RTSP)),unsigned(bool(source&CAM_CONFIGURED)));
    return length>0 && size_t(length)<sizeof(row) && appendRow(FOUND_FILE,FOUND_HEADER,row,length);
  }
  const auto &lan=record.lan;
  char mac[18]={};
  if(lan.arp) snprintf(mac,sizeof(mac),"%02X:%02X:%02X:%02X:%02X:%02X",
    lan.mac[0],lan.mac[1],lan.mac[2],lan.mac[3],lan.mac[4],lan.mac[5]);
  int length=snprintf(row,sizeof(row),"%08lX,%llu,%02X:%02X:%02X:%02X:%02X:%02X,%lu,%u.%u.%u.%u,%s,%s\n",
    static_cast<unsigned long>(bootId),static_cast<unsigned long long>(record.at),
    b[0],b[1],b[2],b[3],b[4],b[5],static_cast<unsigned long>(lan.epoch),
    unsigned(lan.ip>>24),unsigned(lan.ip>>16&255),unsigned(lan.ip>>8&255),unsigned(lan.ip&255),lan.arp?"ARP":"ICMP",mac);
  if(length<=0 || size_t(length)>=sizeof(row) || !appendRow(HOST_FILE,HOST_HEADER,row,length)) return false;
  ++hosts;
  return true;
}
bool readCameras() {
  FILE *file=fopen(CAMERA_FILE,"r");
  if(!file && errno==ENOENT && appendRow(CAMERA_FILE,CAMERA_HEADER,nullptr,0)) file=fopen(CAMERA_FILE,"r");
  if(!file) return false;
  uint8_t count=0;
  SavedCamera list[SD_CAMERA_LIMIT],entry;
  char row[224];
  while(fgets(row,sizeof(row),file)) {
    size_t length=strlen(row);
    if(length && row[length-1]!='\n' && !feof(file)) {
      int byte;
      do {byte=fgetc(file);} while(byte!=EOF && byte!='\n');
      continue;
    }
    if(!parseSavedCamera(row,entry)) continue;
    uint8_t i=0;
    while(i<count && (memcmp(list[i].bssid,entry.bssid,6) || strcmp(list[i].label,entry.label))) ++i;
    if(i<SD_CAMERA_LIMIT) {
      list[i]=entry;
      if(i==count) ++count;
    }
  }
  bool ok=!ferror(file);
  if(fclose(file)!=0) ok=false;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  erasePasskey(cameras,sizeof(cameras));
  if(ok) memcpy(cameras,list,sizeof(cameras));
  cameraCount.store(ok?count:0);
  xSemaphoreGive(loginLock);
  erasePasskey(row,sizeof(row));erasePasskey(list,sizeof(list));erasePasskey(&entry,sizeof(entry));
  return ok;
}
bool archiveName(const char *name) {
  if(strlen(name)!=29 || memcmp(name,"cameras/",8) || name[16]!='-' || strcmp(name+25,".jpg")) return false;
  for(int i=8;i<25;++i) if(i!=16 && !((name[i]>='0' && name[i]<='9') || (name[i]>='A' && name[i]<='F'))) return false;
  return true;
}
void addRecent(const RecentSnapshot &entry) {
  if(recentCount<RECENT_SNAPSHOT_LIMIT) ++recentCount;
  for(int i=recentCount-1;i>0;--i) recent[i]=recent[i-1];
  recent[0]=entry;
}
bool snapshotFields(char *row,char *(&fields)[10]) {
  row[strcspn(row,"\r\n")]=0;
  fields[0]=row;
  for(int i=1;i<10;++i) {
    char *comma=strchr(fields[i-1],',');
    if(!comma) return false;
    *comma=0;fields[i]=comma+1;
  }
  return !strcmp(fields[6],"saved") && archiveName(fields[9]);
}
void restoreRecent() {
  FILE *file=fopen(CHECK_FILE,"r");
  if(!file) return;
  char row[192];
  RecentSnapshot list[RECENT_SNAPSHOT_LIMIT];
  uint32_t total=0;
  while(fgets(row,sizeof(row),file)) {
    if(!strchr(row,'\n') && !feof(file)) {
      int byte;
      do {byte=fgetc(file);} while(byte!=EOF && byte!='\n');
      continue;
    }
    char *fields[10];
    if(!snapshotFields(row,fields)) continue;
    auto &entry=list[total++%RECENT_SNAPSHOT_LIMIT];
    snprintf(entry.file,sizeof(entry.file),"%s",fields[9]);
    snprintf(entry.label,sizeof(entry.label),"%s",fields[3]);
    snprintf(entry.address,sizeof(entry.address),"%s",fields[4]);
  }
  bool ok=!ferror(file);
  fclose(file);
  if(!ok) return;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  recentCount=0;
  uint32_t start=total>RECENT_SNAPSHOT_LIMIT?total-RECENT_SNAPSHOT_LIMIT:0;
  for(uint32_t i=start;i<total;++i) addRecent(list[i%RECENT_SNAPSHOT_LIMIT]);
  images.store(total);
  xSemaphoreGive(loginLock);
}
bool writeSnapshot(const ArchiveJob &job,char (&filename)[40]) {
  if(mkdir("/sd/cameras",0777)!=0 && errno!=EEXIST) return false;
  snprintf(filename,sizeof(filename),"cameras/%08lX-%08lX.jpg",
    static_cast<unsigned long>(bootId),static_cast<unsigned long>(job.operation));
  char path[48];snprintf(path,sizeof(path),"/sd/%s",filename);
  int file=open(path,O_WRONLY|O_CREAT|O_EXCL,0666);
  if(file<0) return false;
  bool ok=true;
  char block[512];
  for(size_t offset=0;ok && offset<job.image->size();) {
    size_t n=job.image->read(offset,reinterpret_cast<uint8_t *>(block),sizeof(block));
    ok=n && writeAll(file,block,n);
    offset+=n;
  }
  if(ok) ok=fsync(file)==0;
  if(close(file)!=0) ok=false;
  if(!ok) unlink(path); // The failed file was created exclusively by this job.
  return ok;
}
const char *checkResult(uint8_t error) {
  switch(error) {
    case CAM_HTTP:return "http_error";
    case CAM_TIMEOUT:return "timeout";
    case CAM_ADDRESS:return "outside_lan";
    case CAM_FORMAT:return "format";
    case CAM_SIZE:return "too_large";
    case CAM_MEMORY:return "memory";
    default:return "transport";
  }
}
void processArchive() {
  ArchiveJob job{};
  xSemaphoreTake(loginLock,portMAX_DELAY);
  if(archiveQueued) {job=queuedArchive;queuedArchive={};archiveQueued=false;}
  xSemaphoreGive(loginLock);
  if(!job.operation) return;
  char filename[40]={};
  bool hasImage=job.image!=nullptr;
  bool saved=hasImage && writeSnapshot(job,filename);
  size_t bytes=saved?job.image->size():0;
  if(job.image) job.image->release();
  const auto *b=job.bssid;
  char row[192];
  int length=snprintf(row,sizeof(row),"%08lX,%llu,%02X:%02X:%02X:%02X:%02X:%02X,%s,%u.%u.%u.%u,%s,%s,%u,%u,%s\n",
    static_cast<unsigned long>(bootId),static_cast<unsigned long long>(job.at),b[0],b[1],b[2],b[3],b[4],b[5],job.label,
    unsigned(job.ip>>24),unsigned(job.ip>>16&255),unsigned(job.ip>>8&255),unsigned(job.ip&255),
    job.automatic?"scheduled":"manual",saved?"saved":hasImage?"storage_error":checkResult(job.error),
    unsigned(job.httpStatus),unsigned(bytes),saved?filename:"");
  bool logged=length>0 && size_t(length)<sizeof(row) && appendRow(CHECK_FILE,CHECK_HEADER,row,length);
  if(!logged || (hasImage && !saved)) ++errors;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  if(saved) {
    RecentSnapshot entry;
    snprintf(entry.file,sizeof(entry.file),"%s",filename);
    snprintf(entry.label,sizeof(entry.label),"%s",job.label);
    snprintf(entry.address,sizeof(entry.address),"%u.%u.%u.%u",
      unsigned(job.ip>>24),unsigned(job.ip>>16&255),unsigned(job.ip>>8&255),unsigned(job.ip&255));
    addRecent(entry);
    ++images;
  }
  archiveStatus=saved?(logged?SD_ARCHIVE_SAVED:SD_ARCHIVE_IMAGE_ONLY):
    logged && !hasImage?SD_ARCHIVE_LOGGED:SD_ARCHIVE_ERROR;
  archiveBusy.store(false);
  xSemaphoreGive(loginLock);
}
CameraImage *readSnapshotFile(const char *relative) {
  char path[48];snprintf(path,sizeof(path),"/sd/%s",relative);
  int file=open(path,O_RDONLY);
  if(file<0) return nullptr;
  off_t length=lseek(file,0,SEEK_END);
  bool ok=length>=4 && size_t(length)<=CAMERA_JPEG_LIMIT && lseek(file,0,SEEK_SET)==0;
  auto *image=ok?new(std::nothrow) CameraImage:nullptr;
  ok=image!=nullptr;
  uint8_t block[512];
  while(ok && image->size()<size_t(length)) {
    ssize_t count=read(file,block,sizeof(block));
    ok=count>0 && size_t(count)<=size_t(length)-image->size() && image->append(block,count);
  }
  if(close(file)!=0) ok=false;
  if(!ok && image) {image->release();image=nullptr;}
  return image;
}
SnapshotRead latestCameraFile(const uint8_t *bssid,uint32_t ip,uint32_t operation,char (&file)[40]) {
  int log=open(CHECK_FILE,O_RDONLY);
  if(log<0) return errno==ENOENT?SNAP_READ_MISSING:SNAP_READ_ERROR;
  char mac[18],addr[16];
  snprintf(mac,sizeof(mac),"%02X:%02X:%02X:%02X:%02X:%02X",bssid[0],bssid[1],bssid[2],bssid[3],bssid[4],bssid[5]);
  snprintf(addr,sizeof(addr),"%u.%u.%u.%u",unsigned(ip>>24),unsigned(ip>>16&255),unsigned(ip>>8&255),unsigned(ip&255));
  char block[512],row[192]={};
  size_t cursor=sizeof(row)-1;
  bool overflow=false,failed=false;
  auto match=[&]() {
    if(overflow || cursor==sizeof(row)-1) return false;
    char *fields[10];
    if(!snapshotFields(row+cursor,fields) || strcmp(fields[2],mac) || strcmp(fields[4],addr)) return false;
    snprintf(file,sizeof(file),"%s",fields[9]);
    return true;
  };
  off_t offset=lseek(log,0,SEEK_END);
  failed=offset<0;
  while(offset>0 && !file[0]) {
    if(sdSnapshotReadState(operation)!=SNAP_READ_PENDING) {failed=true;break;}
    size_t count=offset>off_t(sizeof(block))?sizeof(block):size_t(offset);
    offset-=count;
    if(lseek(log,offset,SEEK_SET)!=offset || read(log,block,count)!=ssize_t(count)) {failed=true;break;}
    while(count) {
      char c=block[--count];
      if(c=='\n') {
        if(match()) break;
        cursor=sizeof(row)-1;overflow=false;
      } else if(cursor) row[--cursor]=c;
      else overflow=true;
    }
  }
  if(!failed && !file[0]) match();
  close(log);
  return failed?SNAP_READ_ERROR:file[0]?SNAP_READ_READY:SNAP_READ_MISSING;
}
void processSnapshotRead() {
  char file[40]={};
  uint8_t bssid[6];
  uint32_t cameraIp=0;
  uint32_t operation=0;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  if(queuedFile[0] || queuedCameraIp) {
    operation=readOperation;
    memcpy(file,queuedFile,sizeof(file));queuedFile[0]=0;
    memcpy(bssid,queuedCameraBssid,sizeof(bssid));cameraIp=queuedCameraIp;queuedCameraIp=0;
  }
  xSemaphoreGive(loginLock);
  if(!operation) return;
  SnapshotRead result=cameraIp?latestCameraFile(bssid,cameraIp,operation,file):SNAP_READ_READY;
  CameraImage *image=result==SNAP_READ_READY?readSnapshotFile(file):nullptr;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  if(readOperation==operation && reviewing.load()) {
    readImage=image;image=nullptr;
    readState=readImage?SNAP_READ_READY:result==SNAP_READ_MISSING?SNAP_READ_MISSING:SNAP_READ_ERROR;
  }
  xSemaphoreGive(loginLock);
  if(image) image->release();
}
int loginIndex(const SavedLogin *list,int count,const uint8_t *bssid) {
  for(int i=0;i<count;++i) if(!memcmp(list[i].bssid,bssid,6)) return i;
  return -1;
}
bool readLogins() {
  FILE *file=fopen(LOGIN_FILE,"r");
  if(!file && errno==ENOENT && appendRow(LOGIN_FILE,LOGIN_HEADER,nullptr,0)) file=fopen(LOGIN_FILE,"r");
  if(!file) return false;
  SavedLogin list[SD_LOGIN_LIMIT]={},login{};
  int count=0;
  char row[160];
  while(fgets(row,sizeof(row),file)) {
    size_t length=strlen(row);
    if(length && row[length-1]!='\n' && !feof(file)) {
      int next;
      do {next=fgetc(file);} while(next!=EOF && next!='\n');
      continue;
    }
    if(!parseSavedLogin(row,login)) continue;
    int i=loginIndex(list,count,login.bssid);
    if(i>=0) list[i]=login;
    else if(count<int(SD_LOGIN_LIMIT)) list[count++]=login;
  }
  bool ok=!ferror(file);
  if(fclose(file)!=0) ok=false;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  erasePasskey(saved,sizeof(saved));
  if(ok) memcpy(saved,list,sizeof(saved));
  loginCount.store(ok?count:0);
  xSemaphoreGive(loginLock);
  erasePasskey(row,sizeof(row));erasePasskey(list,sizeof(list));erasePasskey(&login,sizeof(login));
  return ok;
}
bool saveLogin(const SavedLogin &login) {
  int count=loginCount.load();
  int i=loginIndex(saved,count,login.bssid);
  if(i>=0 && !strcmp(saved[i].passkey,login.passkey)) return true;
  if(i<0 && count==int(SD_LOGIN_LIMIT)) {++errors;return true;}
  char row[160];
  size_t length=formatSavedLogin(row,sizeof(row),login);
  bool ok=length && appendRow(LOGIN_FILE,LOGIN_HEADER,row,length);
  erasePasskey(row,sizeof(row));
  if(!ok) return false;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  saved[i<0?count:i]=login;
  if(i<0) loginCount.store(count+1);
  xSemaphoreGive(loginLock);
  return true;
}
void takeLogin(SavedLogin &login,bool &hasLogin) {
  xSemaphoreTake(loginLock,portMAX_DELAY);
  if(savePending) {
    login=pendingLogin;hasLogin=true;
    erasePasskey(&pendingLogin,sizeof(pendingLogin));savePending=false;
  }
  xSemaphoreGive(loginLock);
}
void retryCard() {
  phase.store(SD_RETRY);
  xSemaphoreTake(loginLock,portMAX_DELAY);
  for(auto &receipt:portReceipts) if(receipt.status==PortLogStatus::Writing) receipt.status=PortLogStatus::Error;
  erasePasskey(saved,sizeof(saved));loginCount.store(0);
  erasePasskey(cameras,sizeof(cameras));cameraCount.store(0);
  recentCount=0;images.store(0);
  CameraImage *abandoned=nullptr;
  if(archiveQueued) {
    abandoned=queuedArchive.image;
    queuedArchive={};archiveQueued=false;
    archiveStatus=SD_ARCHIVE_ERROR;archiveBusy.store(false);
  }
  queuedFile[0]=0;queuedCameraIp=0;
  if(readState==SNAP_READ_PENDING) readState=SNAP_READ_ERROR;
  xSemaphoreGive(loginLock);
  if(abandoned) abandoned->release();
  SD.end();
  vTaskDelay(pdMS_TO_TICKS(5000));
}
void task(void *) {
  SPI.begin(SD_SCK,SD_MISO,SD_MOSI,SD_CS);
  Observation record{};
  bool hasRecord=false,hasLogin=false;
  SavedLogin login{};
  PortLogFile portFile;
  for(;;) {
    if(phase.load()!=SD_READY) {
      phase.store(SD_MOUNTING);
      if(!SD.begin(SD_CS,SPI,8000000,MOUNT,1,false) || !readLogins()) {
        ++errors;retryCard();continue;
      }
      phase.store(SD_READY);
      if(!readCameras()) ++errors;
      restoreRecent();
    }
    processArchive();
    processSnapshotRead();
    takeLogin(login,hasLogin);
    if(hasLogin) {
      if(!saveLogin(login)) {++errors;retryCard();continue;}
      erasePasskey(&login,sizeof(login));hasLogin=false;
    }
    PortLogRow portRow;
    const bool wrotePort=portRows && xQueueReceive(portRows,&portRow,0)==pdTRUE;
    if(wrotePort && sdPortLogStatus(portRow.id)!=PortLogStatus::Error) {
      if(!writePortLog(portRow,portFile)) {
        setPortReceipt(portRow.id,PortLogStatus::Error);
        ++errors;retryCard();continue;
      }
      if(portRow.event==PortLogEvent::End) setPortReceipt(portRow.id,PortLogStatus::Saved);
    }
    if(!hasRecord) hasRecord=xQueueReceive(events,&record,wrotePort?0:pdMS_TO_TICKS(200))==pdTRUE;
    if(hasRecord) {
      if(appendObservation(record)) hasRecord=false;
      else {++errors;retryCard();}
    }
    vTaskDelay(1);
  }
}
}

void sdStorageStart(bool supported) {
  if(!supported) return;
  events=xQueueCreate(48,sizeof(Observation));
  portRows=xQueueCreate(24,sizeof(PortLogRow));
  loginLock=xSemaphoreCreateMutex();
  bootId=esp_random();
  if(events && loginLock && xTaskCreatePinnedToCore(task,"sd-card",5120,nullptr,1,nullptr,1)==pdPASS) {
    started.store(true);
    return;
  }
  if(events) {vQueueDelete(events);events=nullptr;}
  if(portRows) {vQueueDelete(portRows);portRows=nullptr;}
  if(loginLock) {vSemaphoreDelete(loginLock);loginLock=nullptr;}
  ++errors;
}

bool sdBeginPortLog(const PortLogRow &row) {
  if(!started.load() || !portRows || phase.load()!=SD_READY) return false;
  setPortReceipt(row.id,PortLogStatus::Writing,true);
  sdAppendPortLog(row);
  return sdPortLogStatus(row.id)==PortLogStatus::Writing;
}

void sdAppendPortLog(const PortLogRow &row) {
  if(sdPortLogStatus(row.id)!=PortLogStatus::Writing) return;
  if(xQueueSend(portRows,&row,0)!=pdTRUE) {setPortReceipt(row.id,PortLogStatus::Error);++errors;}
}

bool sdPortLogHasRoom() {
  // Leave room for six in-flight findings, a host summary and the end record on Stop.
  return portRows && uxQueueSpacesAvailable(portRows)>=16;
}

PortLogStatus sdPortLogStatus(uint32_t id) {
  if(!started.load() || !loginLock || !id) return PortLogStatus::Unavailable;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  const auto &receipt=portReceipts[id%4];
  PortLogStatus status=receipt.id==id?receipt.status:PortLogStatus::Unavailable;
  xSemaphoreGive(loginLock);
  return status;
}

void sdPortLogName(uint32_t id,char (&name)[SD_PORT_NAME_SIZE]) {
  name[0]=0;
  if(!started.load() || !loginLock || !id) return;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  const auto &receipt=portReceipts[id%4];
  if(receipt.id==id) memcpy(name,receipt.name,sizeof(receipt.name));
  xSemaphoreGive(loginLock);
}
SdStatus sdStorageStatus() {
  SdStatus status;
  status.phase=phase.load();status.logins=loginCount.load();
  status.networks=networks.load();status.hosts=hosts.load();status.dropped=dropped.load();status.errors=errors.load();
  status.images=images.load();status.cameras=cameraCount.load();
  return status;
}
void sdObserveWifi(const uint8_t *bssid,const uint8_t *ssid,uint8_t length,uint8_t channel,int8_t rssi) {
  if(!started.load() || length>32 || !hasHostMac(bssid)) return;
  uint64_t key=wifiRecordKey(bssid,ssid,length);
  for(uint64_t old:observed) if(old==key) return;
  Observation record{};
  record.at=esp_timer_get_time()/1000;
  memcpy(record.bssid,bssid,6);
  record.wifi.length=length;record.wifi.channel=channel;record.wifi.rssi=rssi;
  if(length) memcpy(record.wifi.ssid,ssid,length);
  if(xQueueSend(events,&record,0)==pdTRUE) observed[nextObserved++%192]=key;
  else ++dropped;
}
void sdObserveHost(const uint8_t *bssid,uint32_t epoch,uint32_t ip,const uint8_t *mac) {
  if(!started.load()) return;
  Observation record{};
  record.kind=HOST_RECORD;record.at=esp_timer_get_time()/1000;
  memcpy(record.bssid,bssid,6);
  record.lan.epoch=epoch;record.lan.ip=ip;record.lan.arp=mac!=nullptr;
  if(mac) memcpy(record.lan.mac,mac,6);
  if(xQueueSend(events,&record,0)!=pdTRUE) ++dropped;
}
void sdObserveCamera(const uint8_t *bssid,uint32_t ip,uint8_t sources) {
  if(!started.load() || phase.load()!=SD_READY) return;
  Observation record{};
  record.kind=CAMERA_RECORD;record.at=esp_timer_get_time()/1000;
  memcpy(record.bssid,bssid,6);
  record.camera.ip=ip;record.camera.sources=sources;
  if(xQueueSend(events,&record,0)!=pdTRUE) ++dropped;
}
bool sdCameraProfile(const uint8_t *bssid,int index,SavedCamera &profile) {
  if(!started.load() || phase.load()!=SD_READY || !cameraCount.load()) return false;
  bool found=false;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  for(int i=0;i<cameraCount.load();++i) if(!memcmp(cameras[i].bssid,bssid,6) && index--==0) {
    profile=cameras[i];found=true;break;
  }
  xSemaphoreGive(loginLock);
  return found;
}
bool sdCameraProfileFor(const uint8_t *bssid,uint32_t cameraIp,SavedCamera &profile) {
  if(!started.load() || phase.load()!=SD_READY || !cameraCount.load()) return false;
  bool found=false;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  for(int i=0;i<cameraCount.load();++i) if(cameras[i].cameraIp==cameraIp && !memcmp(cameras[i].bssid,bssid,6)) {
    profile=cameras[i];found=true;break;
  }
  xSemaphoreGive(loginLock);
  return found;
}
bool sdRecordCameraCheck(const uint8_t *bssid,const CameraState &camera,const char *label,bool automatic,CameraImage *image) {
  if(!started.load() || phase.load()!=SD_READY || !camera.operation || !camera.targetIp) return false;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  bool accept=!archiveBusy.load() && phase.load()==SD_READY;
  if(accept) {
    if(image) image->retain();
    queuedArchive={};
    queuedArchive.at=esp_timer_get_time()/1000;queuedArchive.ip=camera.targetIp;
    queuedArchive.operation=camera.operation;queuedArchive.error=camera.error;queuedArchive.httpStatus=camera.httpStatus;
    queuedArchive.automatic=automatic;queuedArchive.image=image;
    memcpy(queuedArchive.bssid,bssid,6);
    snprintf(queuedArchive.label,sizeof(queuedArchive.label),"%s",label);
    archiveOperation=camera.operation;archiveStatus=SD_ARCHIVE_PENDING;archiveQueued=true;
    archiveBusy.store(true);
  }
  xSemaphoreGive(loginLock);
  return accept;
}
bool sdCameraBusy() {return archiveBusy.load();}
SdArchive sdCameraArchive(uint32_t operation) {
  if(!started.load()) return SD_ARCHIVE_NONE;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  SdArchive result=operation==archiveOperation?archiveStatus:SD_ARCHIVE_NONE;
  xSemaphoreGive(loginLock);
  return result;
}
int sdRecentSnapshots(RecentSnapshot (&list)[RECENT_SNAPSHOT_LIMIT]) {
  if(!started.load()) return 0;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  int count=recentCount;
  memcpy(list,recent,count*sizeof(RecentSnapshot));
  xSemaphoreGive(loginLock);
  return count;
}
void sdSnapshotReview(bool open) {
  reviewing.store(open);
  if(open || !started.load()) return;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  ++readOperation;readState=SNAP_READ_IDLE;queuedFile[0]=0;queuedCameraIp=0;
  CameraImage *image=readImage;readImage=nullptr;
  xSemaphoreGive(loginLock);
  if(image) image->release();
}
bool sdSnapshotReviewing() {return reviewing.load();}
static uint32_t queueSnapshotRead(const char *file,const uint8_t *bssid,uint32_t cameraIp) {
  if(!started.load() || !reviewing.load() || phase.load()!=SD_READY) return 0;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  uint32_t operation=++readOperation;
  snprintf(queuedFile,sizeof(queuedFile),"%s",file);
  queuedCameraIp=cameraIp;
  if(bssid) memcpy(queuedCameraBssid,bssid,sizeof(queuedCameraBssid));
  readState=SNAP_READ_PENDING;
  CameraImage *image=readImage;readImage=nullptr;
  xSemaphoreGive(loginLock);
  if(image) image->release();
  return operation;
}
uint32_t sdReadSnapshot(const char *file) {
  return archiveName(file)?queueSnapshotRead(file,nullptr,0):0;
}
uint32_t sdReadLatestCameraSnapshot(const uint8_t *bssid,uint32_t cameraIp) {
  return cameraIp?queueSnapshotRead("",bssid,cameraIp):0;
}
SnapshotRead sdSnapshotReadState(uint32_t operation) {
  if(!started.load()) return SNAP_READ_ERROR;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  SnapshotRead result=operation==readOperation?readState:SNAP_READ_ERROR;
  xSemaphoreGive(loginLock);
  return result;
}
CameraImage *sdTakeSnapshot(uint32_t operation) {
  if(!started.load()) return nullptr;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  CameraImage *result=nullptr;
  if(operation==readOperation) {result=readImage;readImage=nullptr;}
  xSemaphoreGive(loginLock);
  return result;
}
bool sdLookupLogin(const uint8_t *bssid,char (&passkey)[WLAN_PASSKEY_MAX+1]) {
  if(!started.load() || phase.load()!=SD_READY || !loginCount.load()) return false;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  int i=loginIndex(saved,loginCount.load(),bssid);
  if(i>=0) memcpy(passkey,saved[i].passkey,sizeof(saved[i].passkey));
  xSemaphoreGive(loginLock);
  return i>=0;
}
void sdRememberLogin(const uint8_t *bssid,const char *passkey) {
  if(!started.load()) return;
  xSemaphoreTake(loginLock,portMAX_DELAY);
  if(savePending) ++dropped;
  memcpy(pendingLogin.bssid,bssid,6);
  erasePasskey(pendingLogin.passkey,sizeof(pendingLogin.passkey));
  memcpy(pendingLogin.passkey,passkey,strnlen(passkey,WLAN_PASSKEY_MAX));
  savePending=true;
  xSemaphoreGive(loginLock);
}
