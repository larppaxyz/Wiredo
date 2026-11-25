#include "camera_preview.h"
#include "ui_theme.h"
#include <esp32/rom/tjpgd.h>
#include <algorithm>

namespace {
constexpr int PREVIEW_WIDTH=300;
struct Preview {
  const CameraImage &image;
  size_t position;
  int x,y,tileTop,tileBottom;
};
UINT readInput(JDEC *decoder,BYTE *destination,UINT requested) {
  auto &p=*static_cast<Preview *>(decoder->device);
  size_t count=p.image.read(p.position,destination,requested);
  p.position+=count;
  return count;
}
UINT drawBlock(JDEC *decoder,void *bitmap,JRECT *area) {
  auto &p=*static_cast<Preview *>(decoder->device);
  int width=area->right-area->left+1;
  int first=std::max(p.tileTop,p.y+area->top),last=std::min(p.tileBottom,p.y+area->bottom+1);
  for(int y=first;y<last;++y) {
    const auto *color=static_cast<const uint8_t *>(bitmap)+(y-p.y-area->top)*width*3;
    for(int x=p.x+area->left;x<=p.x+area->right;++x,color+=3) {
      uint16_t rgb=(uint16_t(color[0]&0xF8)<<8)|(uint16_t(color[1]&0xFC)<<3)|(color[2]>>3);
      canvas.drawPixel(x,y,rgb);
    }
  }
  return 1;
}
}

bool paintCameraJpeg(const CameraImage &image,int tileTop,int tileHeight,int top,int previewHeight) {
  static_assert(JD_FORMAT==0,"Preview expects the ESP32 ROM RGB888 output");
  static uint32_t work[1152];
  Preview target{image,0,0,0,tileTop,tileTop+tileHeight};
  JDEC decoder{};
  if(jd_prepare(&decoder,readInput,work,sizeof(work),&target)!=JDR_OK) return false;
  for(int scale=0;scale<=3;++scale) {
    int divisor=1<<scale;
    int width=(decoder.width+divisor-1)/divisor,height=(decoder.height+divisor-1)/divisor;
    if(!width || !height || width>PREVIEW_WIDTH || height>previewHeight) continue;
    target.x=(320-width)/2;target.y=top+(previewHeight-height)/2;
    if(target.tileTop>=target.y+height || target.tileBottom<=target.y) return true;
    return jd_decomp(&decoder,drawBlock,scale)==JDR_OK;
  }
  return false;
}
