#include "camera_image.h"
#include <algorithm>
#include <new>
#include <string.h>

CameraImage::~CameraImage() {
  while(first) {
    Block *next=first->next;
    delete first;
    first=next;
  }
}
bool CameraImage::append(const uint8_t *data,size_t count) {
  while(count) {
    if(!last || last->length==BLOCK_SIZE) {
      Block *next=new(std::nothrow) Block;
      if(!next) return false;
      next->next=nullptr;next->length=0;
      if(last) last->next=next;
      else first=next;
      last=next;
    }
    size_t n=std::min(count,BLOCK_SIZE-last->length);
    memcpy(last->data+last->length,data,n);
    last->length+=n;length+=n;count-=n;data+=n;
  }
  return true;
}
size_t CameraImage::read(size_t offset,uint8_t *destination,size_t count) const {
  if(offset>=length) return 0;
  size_t remaining=std::min(count,length-offset);
  size_t result=remaining;
  if(!destination) return result;
  const Block *block=first;
  while(offset>=block->length) {offset-=block->length;block=block->next;}
  while(remaining) {
    size_t n=std::min(remaining,block->length-offset);
    memcpy(destination,block->data+offset,n);
    destination+=n;remaining-=n;
    offset=0;block=block->next;
  }
  return result;
}
