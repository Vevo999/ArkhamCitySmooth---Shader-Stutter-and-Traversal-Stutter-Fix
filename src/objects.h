#pragma once
#include <windows.h>

// Draws objects from farther away. percent: 150 = one and a half times the game's distance.
void ObjectsInit(unsigned percent);
// Main thread, once per frame.
void ObjectsFrame();
void ObjectsReport();
// check: the start of the game's distance check. False if the code there is not the expected one.
bool ObjectsPatch(BYTE* check, float distance);
// compare: where the game uses its distance number for buildings; scale: that number.
bool BuildingsFind(const BYTE* compare, float* scale);
void BuildingsFrame(float distance);
