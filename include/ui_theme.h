#pragma once
#include <TFT_eSPI.h>

enum Color : uint16_t {
  BG=0x0021,PANEL=0x0843,MUTED=0x64EF,WHITE=0xEFFF,CYAN=0x07FF,
  BLUE=0x6BFF,GREEN=0x47F0,GRID=0x1167,RED=0xFAAA,TRAIL=0x0945,
  BEAM=0x1D4C,ICE=0xA7FF,DIMRED=0x8127,DIMBLUE=0x2950,AMBER=0xFE49,DARK=0x0042
};
extern TFT_eSprite canvas;
uint16_t blend(uint16_t a,uint16_t b,float t);
void gradientRect(int x,int y,int w,int h,uint16_t top,uint16_t bottom);
void clearScene();
void presentTile();
void text(const String &s,int x,int y,int font=1,int color=WHITE,int bg=-1);
String fit(const char *s,int width,int font=2);
String ipText(uint32_t ip);
String macText(const uint8_t *mac);
void button(int x,int y,int w,int h,const String &s,bool active=false,int color=CYAN);
void cameraGlyph(int x,int y,bool retrieved,uint16_t color);
