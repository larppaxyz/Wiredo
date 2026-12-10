#pragma once
#include "radio.h"

bool lanActive();
bool lanPrivateScreen();
bool lanShowingHosts();
bool lanNeedsPaint();
void lanEnter(const uint8_t *bssid=nullptr);
void lanExit();
void lanDiscardEntry();
void lanUpdate(const NetworkState &network);
void lanPaint(const RadioSnapshot &state,uint32_t now,int tileTop,int tileHeight);
const Contact *lanTap(const RadioSnapshot &state,int x,int y,uint32_t now);
const char *hostMethods(uint8_t mask);
