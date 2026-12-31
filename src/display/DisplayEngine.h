#pragma once

#include <Arduino.h>
#include <Adafruit_GFX.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <U8g2_for_Adafruit_GFX.h>
#include "hardware_config.h"

class DisplayEngine {
public:
  bool begin(PanelDriver driver, ColorOrder colorOrder = ColorOrder::BRG);
  void beginFrame();
  void endFrame();
  void clear();

  void setColorOrder(ColorOrder order) { _colorOrder = order; }
  ColorOrder colorOrder() const { return _colorOrder; }

  void setBrightnessPct(uint8_t requestedPct, uint8_t ceilingPct);
  uint8_t currentBrightnessPct() const { return _currentBrightnessPct; }

  void pauseForFlashOp();
  void resumeAfterFlashOp();

  // Drawing primitives
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
  void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
  void drawPixel(int16_t x, int16_t y, uint16_t color);

  void drawTextSmall(int16_t x, int16_t baselineY, const char* utf8, uint16_t color, uint8_t align = 0);
  int16_t measureTextSmall(const char* utf8);
  void drawTextSmallClipped(int16_t textX, int16_t baselineY, int16_t clipX, int16_t clipW, const char* utf8, uint16_t color);
  void drawScrollingTextSmall(int16_t clipX, int16_t baselineY, int16_t clipW, const char* utf8, uint16_t color, uint32_t nowMs);
  void drawTextClock(int16_t x, int16_t baselineY, const char* utf8, uint16_t color, uint8_t align = 0);

  void drawRgb565Bitmap(int16_t x, int16_t y, int16_t w, int16_t h, const uint16_t* pixels);
  void drawRightPlaneIcon(int16_t x, int16_t y, uint16_t color);
  void drawWifiIcon(int16_t x, int16_t y, uint16_t color);
  void drawCrossedWifiIcon(int16_t x, int16_t y, uint16_t iconColor, uint16_t slashColor);
  void drawMosaicLogo(int16_t x, int16_t y);
  void drawQrCodeV2(const char* payload, uint8_t eccLevel, int16_t boxX, int16_t boxY);

  static uint16_t color565(uint8_t r, uint8_t g, uint8_t b);
  static uint16_t colorFromHex(const String& hex);

private:
  uint16_t remap565(uint16_t c) const;

  MatrixPanel_I2S_DMA* _dma = nullptr;
  U8G2_FOR_ADAFRUIT_GFX _u8g2;
  GFXcanvas1 _clipCanvas{128, 12};
  U8G2_FOR_ADAFRUIT_GFX _clipU8g2;
  uint8_t _currentBrightnessPct = 35;
  ColorOrder _colorOrder = ColorOrder::BRG;
  bool _dmaPaused = false;
};
