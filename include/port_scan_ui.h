#pragma once

#include "radio.h"

bool portScanVisible();
void portScanOpen(const Contact *host=nullptr);
void portScanOpenInventory(const RadioSnapshot &state);
void portScanClose();
void portScanUpdate(const RadioSnapshot &state,uint32_t now);
void portScanPaint(const RadioSnapshot &state,int tileTop);
bool portScanTap(const RadioSnapshot &state,int x,int y,uint8_t (&wlanBssid)[6]);
