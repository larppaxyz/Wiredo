#include "sd_records.h"
#include "saved_schedule.h"
#include <cassert>
#include <cstring>
#include <string>

int main() {
  const uint8_t bssid[]={0x02,0x12,0x34,0x56,0x78,0x9a};
  const uint8_t another[]={0x02,0x12,0x34,0x56,0x78,0xaa};
  SavedLogin login{};
  assert(parseSavedLogin("02:12:34:56:78:9a,\"Pa,ss\"\" phrase \"\r\n",login));
  assert(!memcmp(login.bssid,bssid,6) && !strcmp(login.passkey,"Pa,ss\" phrase "));
  char row[224];
  size_t count=formatSavedLogin(row,sizeof(row),login);
  SavedLogin loaded{};
  assert(count==strlen(row) && parseSavedLogin(row,loaded) && !memcmp(&loaded,&login,sizeof(login)));
  assert(parseSavedLogin("02:12:34:56:78:9a,My password",loaded) && !strcmp(loaded.passkey,"My password"));
  assert(!parseSavedLogin("02:12:34:56:78:9a,\"unterminated key",loaded));
  assert(!parseSavedLogin("02:12:34:56:78:9a,\"correct key\",extra",loaded));
  assert(!parseSavedLogin("02:12:34:56:78:9a,short",loaded));
  assert(!parseSavedLogin("FF:FF:FF:FF:FF:FF,mysecretkey",loaded));
  assert(!parseSavedLogin("00:00:00:00:00:00,mysecretkey",loaded));
  assert(!parseSavedLogin("bssid,passkey",loaded));
  std::string maxKey="02:12:34:56:78:9a,"+std::string(64,'a');
  assert(parseSavedLogin(maxKey.c_str(),loaded));
  assert(!parseSavedLogin((maxKey+"a").c_str(),loaded));

  uint8_t ssid[]={' ','=','"','x',',',0xc3,0xa4,0};
  count=formatWifiRow(row,sizeof(row),0x1234ABCD,4294967296ull,bssid,ssid,sizeof(ssid),13,-55);
  assert(count==strlen(row) &&
    !strcmp(row,"1234ABCD,4294967296,02:12:34:56:78:9A,13,-55,\"' =\"\"x,???\",203D22782CC3A400\n"));
  count=formatWifiRow(row,sizeof(row),0,123,bssid,nullptr,0,1,-50);
  assert(count==strlen(row) && !strcmp(row,"00000000,123,02:12:34:56:78:9A,1,-50,\"\",\n"));
  assert(wifiRecordKey(bssid,ssid,sizeof(ssid))!=wifiRecordKey(another,ssid,sizeof(ssid)));
  assert(wifiRecordKey(bssid,ssid,sizeof(ssid))!=wifiRecordKey(bssid,nullptr,0));

  SavedSchedule schedule;
  assert(schedule.elapsed(bssid,100)==UINT32_MAX);
  uint32_t beforeWrap=0xFFFFFF00;
  schedule.attempted(bssid,beforeWrap);
  assert(schedule.elapsed(bssid,beforeWrap)==0 && schedule.elapsed(another,beforeWrap)==UINT32_MAX);
  assert(schedule.elapsed(bssid,100)==356);
  assert(schedule.elapsed(bssid,beforeWrap+SavedSchedule::INTERVAL_MS)==SavedSchedule::INTERVAL_MS);
  SavedCamera profile;
  assert(parseSavedCamera("02:12:34:56:78:9a,garage_1,\"http://192.168.1.5:8080/user.jpg?v=1,2\"\r\n",profile));
  assert(!memcmp(profile.bssid,bssid,6) && !strcmp(profile.label,"garage_1"));
  assert(profile.url.ip==0xC0A80105 && profile.url.port==8080 && !strcmp(profile.url.path,"/user.jpg?v=1,2"));
  assert(profile.cameraIp==profile.url.ip);
  assert(parseSavedCamera("02:12:34:56:78:9a,garage,192.168.1.10,http://192.168.1.5:8080/garage.jpg",profile));
  assert(profile.cameraIp==0xC0A8010A && profile.url.ip==0xC0A80105);
  assert(!parseSavedCamera("02:12:34:56:78:9a,garage,192.168.1.0.1,http://192.168.1.5/garage.jpg",profile));
  assert(!parseSavedCamera("02:12:34:56:78:9a,=formula,http://192.168.1.5/user.jpg",profile));
  assert(!parseSavedCamera("02:12:34:56:78:9a,garage,http://192.168.1.5",profile));
  assert(!parseSavedCamera("02:12:34:56:78:9a,garage,rtsp://192.168.1.5/stream",profile));

  char filename[SD_PORT_NAME_SIZE],anotherName[SD_PORT_NAME_SIZE];
  formatPortLogName(filename,false,"router.local",0xC0A80001,321,0xABC123,7);
  assert(!strcmp(filename,"ports-router.local-00ABC123-00000007.csv"));
  formatPortLogName(anotherName,false,"router.local",0xC0A80001,321,0xABC123,8);
  assert(strcmp(filename,anotherName));
  formatPortLogName(filename,false,"../foo / bar:* ",0,321,1,2);
  assert(!strcmp(filename,"ports-foo-bar-00000001-00000002.csv"));
  formatPortLogName(filename,false,"",0xC0A80001,321,1,2);
  assert(!strcmp(filename,"ports-192.168.0.1-00000001-00000002.csv"));
  formatPortLogName(filename,true,nullptr,0,1234567,1,2);
  assert(!strcmp(filename,"lan-1234567-00000001-00000002.csv"));
  formatPortLogName(filename,true,"study wi-fi",0,321,1,2,3);
  assert(!strcmp(filename,"lan-study-wi-fi-00000001-00000002-3.csv"));
}
