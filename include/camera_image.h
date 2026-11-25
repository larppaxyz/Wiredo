#pragma once
#include <stddef.h>
#include <stdint.h>
#include <atomic>

// The ESP32 shares internal RAM with FAT32, Wi-Fi and BLE. Small blocks let
// the JPEG decoder read a snapshot without a single large heap allocation.
class CameraImage {
public:
  CameraImage()=default;
  ~CameraImage();
  CameraImage(const CameraImage &)=delete;
  CameraImage &operator=(const CameraImage &)=delete;

  bool append(const uint8_t *data,size_t count);
  size_t read(size_t offset,uint8_t *destination,size_t count) const;
  size_t size() const {return length;}
  void retain() {++references;}
  void release() {if(--references==0) delete this;}
private:
  static constexpr size_t BLOCK_SIZE=2048;
  struct Block {Block *next;size_t length;uint8_t data[BLOCK_SIZE];};
  Block *first=nullptr,*last=nullptr;
  size_t length=0;
  std::atomic<uint32_t> references{1};
};
