#pragma once
#include <stddef.h>
#include <stdint.h>

constexpr size_t CAMERA_URL_LIMIT=160;
constexpr size_t CAMERA_JPEG_LIMIT=24*1024;
struct CameraUrl {
  uint32_t ip=0;
  uint16_t port=80;
  char path[CAMERA_URL_LIMIT+1]={};
};
bool parseCameraUrl(const char *url,CameraUrl &parsed);
bool parseCameraIp(const char *first,const char *last,uint32_t &ip);
bool cameraPeer(uint32_t ip,uint32_t own,uint32_t mask);
bool onvifProbeMatch(const char *xml,size_t size,const char *messageId);
constexpr char SSDP_CAMERA_TYPE[]="urn:schemas-upnp-org:device:DigitalSecurityCamera:1";
constexpr char RTSP_SERVICE[]="_rtsp._tcp.local";
bool ssdpCameraMatch(const char *response,size_t size);
enum CameraSource : uint8_t { CAM_ONVIF=1,CAM_SSDP=2,CAM_RTSP=4,CAM_CONFIGURED=8,CAM_HOSTNAME=16 };
bool c200Hostname(const char *name);
enum CameraHeader : uint8_t { CAMERA_HEADER_OK,CAMERA_HEADER_BAD,CAMERA_HEADER_HTTP,
  CAMERA_HEADER_FORMAT,CAMERA_HEADER_SIZE };
CameraHeader parseCameraHeader(const char *data,size_t size,uint16_t &status,size_t &bodyLength);
