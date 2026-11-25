#pragma once
#include "network.h"

bool cameraDetailActive();
bool cameraDetailNeedsPaint();
void cameraDetailOpen(const CameraMark &mark,const char *name);
void cameraDetailClose();
void cameraDetailUpdate(const NetworkState &net);
void cameraDetailPaint(int tileTop,int tileHeight);
void cameraDetailRefresh();
