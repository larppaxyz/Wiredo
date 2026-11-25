#pragma once
#include "camera_protocol.h"
#include "camera_image.h"

enum CameraPhase : uint8_t { CAM_IDLE,CAM_DISCOVERING,CAM_DISCOVERED,CAM_FETCHING,CAM_IMAGE,CAM_ERROR };
enum CameraError : uint8_t { CAM_OK,CAM_TRANSPORT,CAM_TIMEOUT,CAM_ADDRESS,CAM_HTTP,CAM_FORMAT,CAM_SIZE,CAM_MEMORY };
constexpr int CAMERA_LIMIT=24;
struct CameraState {
  uint32_t operation=0,targetIp=0,addresses[CAMERA_LIMIT]={};
  uint16_t httpStatus=0;
  uint8_t phase=CAM_IDLE,error=CAM_OK,count=0;
  uint8_t sources[CAMERA_LIMIT]={};
};
bool cameraBegin();
void cameraReset();
void cameraTick(uint32_t now,uint32_t epoch,uint32_t own,uint32_t mask);
const CameraState &cameraState();
uint32_t cameraDiscover(uint32_t epoch);
void cameraNoteCandidate(uint32_t ip,uint8_t source);
uint32_t cameraFetch(uint32_t epoch,const CameraUrl &url,uint32_t cameraIp=0);
void cameraCancel(uint32_t epoch);
// The caller releases any returned image with CameraImage::release().
CameraImage *cameraTakeImage(uint32_t operation);
CameraImage *cameraShareImage(uint32_t operation);
