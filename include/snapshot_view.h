#pragma once

bool snapshotViewActive();
bool snapshotViewNeedsPaint();
void snapshotViewOpen();
void snapshotViewClose();
void snapshotViewUpdate();
void snapshotViewPaint(int tileTop,int tileHeight);
void snapshotViewTap(int x,int y);
