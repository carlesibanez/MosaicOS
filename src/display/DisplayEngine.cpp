#include "DisplayEngine.h"
#include <qrcode.h>
#include <math.h>

bool DisplayEngine::begin(PanelDriver driver, ColorOrder colorOrder) {
  _colorOrder = colorOrder;

  HUB75_I2S_CFG::i2s_pins pins = {
    HardwareConfig::PIN_R1, HardwareConfig::PIN_G1, HardwareConfig::PIN_B1,
    HardwareConfig::PIN_R2, HardwareConfig::PIN_G2, HardwareConfig::PIN_B2,
    HardwareConfig::PIN_A,  HardwareConfig::PIN_B,  HardwareConfig::PIN_C,
    HardwareConfig::PIN_D,  HardwareConfig::PIN_E,
    HardwareConfig::PIN_LAT, HardwareConfig::PIN_OE, HardwareConfig::PIN_CLK
  };

  HUB75_I2S_CFG mxconfig(
    HardwareConfig::PANEL_RES_X,
    HardwareConfig::PANEL_RES_Y,
    HardwareConfig::PANEL_CHAIN,
    pins
  );

  mxconfig.double_buff = true;
  mxconfig.clkphase = false;
  mxconfig.i2sspeed = HUB75_I2S_CFG::HZ_20M;
  mxconfig.latch_blanking = 2;
  mxconfig.setPixelColorDepthBits(6);
  mxconfig.min_refresh_rate = 240;

  switch (driver) {
    case PanelDriver::FM6126A:  mxconfig.driver = HUB75_I2S_CFG::FM6126A;  break;
    case PanelDriver::ICN2038S: mxconfig.driver = HUB75_I2S_CFG::ICN2038S; break;
    case PanelDriver::FM6124:   mxconfig.driver = HUB75_I2S_CFG::FM6124;   break;
    default:                    mxconfig.driver = HUB75_I2S_CFG::SHIFTREG; break;
  }

  _dma = new MatrixPanel_I2S_DMA(mxconfig);
  if (!_dma || !_dma->begin()) {
    return false;
  }

  Serial.printf(
    "[DisplayEngine] Refresh rate: %d Hz (depth=%u, clk=%lu Hz, color=%s)\n",
    _dma->calculated_refresh_rate,
    static_cast<unsigned>(mxconfig.getPixelColorDepthBits()),
    static_cast<unsigned long>(mxconfig.i2sspeed),
    colorOrderToString(_colorOrder)
  );

  _u8g2.begin(*_dma);
  _u8g2.setFontMode(1);
  _u8g2.setFontDirection(0);
  _clipU8g2.begin(_clipCanvas);
  _clipU8g2.setFontMode(1);
  _clipU8g2.setFontDirection(0);
  _clipU8g2.setFont(u8g2_font_6x10_tf);
  _clipU8g2.setForegroundColor(1);
  setBrightnessPct(HardwareConfig::DEFAULT_BRIGHT_PCT, HardwareConfig::DEFAULT_CEILING_PCT);
  clear();
  endFrame();
  return true;
}

void DisplayEngine::beginFrame() {
  if (_dma && !_dmaPaused) {
    _dma->clearScreen();
  }
}

void DisplayEngine::endFrame() {
  if (_dma && !_dmaPaused) {
    _dma->flipDMABuffer();
  }
}

void DisplayEngine::clear() {
  if (_dma && !_dmaPaused) {
    _dma->clearScreen();
  }
}

void DisplayEngine::setBrightnessPct(uint8_t requestedPct, uint8_t ceilingPct) {
  uint8_t ceilVal = constrain(ceilingPct, HardwareConfig::MIN_CEILING_PCT, HardwareConfig::MAX_CEILING_PCT);
  uint8_t pct = min(requestedPct, ceilVal);
  _currentBrightnessPct = pct;

  if (!_dma) return;
  if (pct == 0) {
    _dma->setBrightness8(0);
    return;
  }
  // Smooth gamma-like curve for indoor P2 behind 2mm smoked acrylic (max ~153/255 at 60%)
  float norm = static_cast<float>(pct) / 100.0f;
  uint8_t val = static_cast<uint8_t>(constrain(roundf(powf(norm, 1.35f) * 255.0f), 4.0f, 165.0f));
  _dma->setBrightness8(val);
}

void DisplayEngine::pauseForFlashOp() {
  if (_dma && !_dmaPaused) {
    _dmaPaused = true;
    _dma->clearScreen();
    _dma->flipDMABuffer();
    _dma->setBrightness8(0);
    _dma->stopDMAoutput();
  }
}

void DisplayEngine::resumeAfterFlashOp() {
  // Reboot normally follows OTA; if cancelled, brightness restores on next setBrightnessPct
  _dmaPaused = false;
}

uint16_t DisplayEngine::remap565(uint16_t c) const {
  if (_colorOrder == ColorOrder::RGB) return c;
  uint8_t r = (c >> 8) & 0xF8;
  uint8_t g = (c >> 3) & 0xFC;
  uint8_t b = (c << 3);
  r |= r >> 5;
  g |= g >> 6;
  b |= b >> 5;
  switch (_colorOrder) {
    case ColorOrder::RBG: return color565(r, b, g);
    case ColorOrder::GRB: return color565(g, r, b);
    case ColorOrder::GBR: return color565(g, b, r);
    case ColorOrder::BRG: return color565(b, r, g);
    case ColorOrder::BGR: return color565(b, g, r);
    default:              return c;
  }
}

void DisplayEngine::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  if (_dma && !_dmaPaused) _dma->fillRect(x, y, w, h, remap565(color));
}

void DisplayEngine::drawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  if (_dma && !_dmaPaused) _dma->drawRect(x, y, w, h, remap565(color));
}

void DisplayEngine::drawPixel(int16_t x, int16_t y, uint16_t color) {
  if (_dma && !_dmaPaused) _dma->drawPixel(x, y, remap565(color));
}

void DisplayEngine::drawTextSmall(int16_t x, int16_t baselineY, const char* utf8, uint16_t color, uint8_t align) {
  if (!_dma || _dmaPaused || !utf8) return;
  _u8g2.setFont(u8g2_font_6x10_tf);
  _u8g2.setForegroundColor(remap565(color));
  int16_t drawX = x;
  if (align == 1) {
    drawX = x - _u8g2.getUTF8Width(utf8) / 2;
  } else if (align == 2) {
    drawX = x - _u8g2.getUTF8Width(utf8);
  }
  _u8g2.drawUTF8(drawX, baselineY, utf8);
}

int16_t DisplayEngine::measureTextSmall(const char* utf8) {
  if (!utf8 || !_dma) return 0;
  _u8g2.setFont(u8g2_font_6x10_tf);
  return _u8g2.getUTF8Width(utf8);
}

void DisplayEngine::drawTextSmallClipped(int16_t textX, int16_t baselineY, int16_t clipX, int16_t clipW, const char* utf8, uint16_t color) {
  if (!_dma || _dmaPaused || !utf8 || clipW <= 0) return;
  int16_t w = min<int16_t>(clipW, 128);
  uint16_t mapped = remap565(color);
  _clipCanvas.fillScreen(0);
  _clipU8g2.setFont(u8g2_font_6x10_tf);
  _clipU8g2.setForegroundColor(1);
  _clipU8g2.drawUTF8(textX - clipX, 9, utf8);
  for (int16_t py = 0; py < 12; py++) {
    for (int16_t px = 0; px < w; px++) {
      if (_clipCanvas.getPixel(px, py)) {
        _dma->drawPixel(clipX + px, baselineY - 9 + py, mapped);
      }
    }
  }
}

void DisplayEngine::drawScrollingTextSmall(int16_t clipX, int16_t baselineY, int16_t clipW, const char* utf8, uint16_t color, uint32_t nowMs) {
  if (!_dma || _dmaPaused || !utf8 || clipW <= 0) return;
  int16_t tw = measureTextSmall(utf8);
  if (tw <= clipW) {
    drawTextSmall(clipX, baselineY, utf8, color, 0);
    return;
  }
  int16_t w = min<int16_t>(clipW, 128);
  uint16_t mapped = remap565(color);
  int16_t span = tw + 20;
  int16_t offset = static_cast<int16_t>((nowMs / 65UL) % static_cast<uint32_t>(span));
  _clipCanvas.fillScreen(0);
  _clipU8g2.setFont(u8g2_font_6x10_tf);
  _clipU8g2.setForegroundColor(1);
  _clipU8g2.drawUTF8(-offset, 9, utf8);
  _clipU8g2.drawUTF8(-offset + span, 9, utf8);
  for (int16_t py = 0; py < 12; py++) {
    for (int16_t px = 0; px < w; px++) {
      if (_clipCanvas.getPixel(px, py)) {
        _dma->drawPixel(clipX + px, baselineY - 9 + py, mapped);
      }
    }
  }
}

void DisplayEngine::drawTextClock(int16_t x, int16_t baselineY, const char* utf8, uint16_t color, uint8_t align) {
  if (!_dma || _dmaPaused || !utf8) return;
  _u8g2.setFont(u8g2_font_logisoso22_tn);
  _u8g2.setForegroundColor(remap565(color));
  int16_t drawX = x;
  if (align == 1) {
    drawX = x - _u8g2.getUTF8Width(utf8) / 2;
  } else if (align == 2) {
    drawX = x - _u8g2.getUTF8Width(utf8);
  }
  _u8g2.drawUTF8(drawX, baselineY, utf8);
}

void DisplayEngine::drawRgb565Bitmap(int16_t x, int16_t y, int16_t w, int16_t h, const uint16_t* pixels) {
  if (!_dma || _dmaPaused || !pixels || w <= 0 || h <= 0) return;
  for (int16_t row = 0; row < h; row++) {
    for (int16_t col = 0; col < w; col++) {
      _dma->drawPixel(x + col, y + row, remap565(pixels[row * w + col]));
    }
  }
}

void DisplayEngine::drawRightPlaneIcon(int16_t x, int16_t y, uint16_t color) {
  fillRect(x + 4, y,     2,  1, color);
  fillRect(x + 4, y + 1, 3,  1, color);
  fillRect(x + 5, y + 2, 3,  1, color);
  fillRect(x + 1, y + 3, 9,  1, color);
  fillRect(x,     y + 4, 11, 1, color);
  fillRect(x + 1, y + 5, 9,  1, color);
  fillRect(x + 5, y + 6, 3,  1, color);
  fillRect(x + 4, y + 7, 3,  1, color);
  fillRect(x + 4, y + 8, 2,  1, color);
}

void DisplayEngine::drawWifiIcon(int16_t x, int16_t y, uint16_t color) {
  fillRect(x + 2, y, 5, 1, color);
  drawPixel(x + 1, y + 1, color);
  drawPixel(x + 7, y + 1, color);
  fillRect(x + 3, y + 3, 3, 1, color);
  drawPixel(x + 2, y + 4, color);
  drawPixel(x + 6, y + 4, color);
  fillRect(x + 4, y + 6, 1, 2, color);
}

void DisplayEngine::drawCrossedWifiIcon(int16_t x, int16_t y, uint16_t iconColor, uint16_t slashColor) {
  drawWifiIcon(x, y, iconColor);
  for (int16_t i = 0; i < 8; i++) {
    drawPixel(x + i, y + i, slashColor);
  }
}

void DisplayEngine::drawMosaicLogo(int16_t x, int16_t y) {
  fillRect(x,     y,     7, 7, color565(56, 189, 248));
  fillRect(x + 9, y,     7, 7, color565(129, 140, 248));
  fillRect(x,     y + 9, 7, 7, color565(52, 211, 153));
  fillRect(x + 9, y + 9, 7, 7, color565(245, 158, 11));
}

void DisplayEngine::drawQrCodeV2(const char* payload, uint8_t eccLevel, int16_t boxX, int16_t boxY) {
  if (!_dma || _dmaPaused || !payload) return;
  QRCode qr;
  uint8_t qrData[qrcode_getBufferSize(2)];
  if (qrcode_initText(&qr, qrData, 2, eccLevel, payload) != 0) {
    return;
  }

  const uint16_t white = color565(255, 255, 255);
  const uint16_t black = color565(0, 0, 0);

  // 25x25 * 2px + 4px quiet zone on all sides = 58x58px
  fillRect(boxX, boxY, 58, 58, white);
  for (uint8_t y = 0; y < qr.size; y++) {
    for (uint8_t x = 0; x < qr.size; x++) {
      if (qrcode_getModule(&qr, x, y)) {
        fillRect(boxX + 4 + x * 2, boxY + 4 + y * 2, 2, 2, black);
      }
    }
  }
}

uint16_t DisplayEngine::color565(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

uint16_t DisplayEngine::colorFromHex(const String& hex) {
  if (hex.length() < 7 || hex[0] != '#') {
    return color565(56, 189, 248);
  }
  uint32_t rgb = strtoul(hex.c_str() + 1, nullptr, 16);
  uint8_t r = (rgb >> 16) & 0xFF;
  uint8_t g = (rgb >> 8) & 0xFF;
  uint8_t b = rgb & 0xFF;
  return color565(r, g, b);
}
