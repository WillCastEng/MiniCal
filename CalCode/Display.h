#pragma once

#include <Arduino.h>

bool beginDisplay();
bool beginFrame();
void presentFrame();
void setScreenAwake(bool awake);
void fillScreen(uint16_t color);
void box(int x, int y, int width, int height, uint16_t color);
void drawText(int x, int y, const char* text, uint16_t color, uint16_t background, int scale);
