#include "display.h"
#include <LovyanGFX.hpp>
#include <ctype.h>
#include <driver/gpio.h>
#include <math.h>
#include <time.h>

namespace {

#ifdef DISPLAY_GC9B72
using ActivePanel = lgfx::Panel_GC9B72;
constexpr int kScreenW = 360;
constexpr int kScreenH = 360;
constexpr int kCx = 180;
constexpr int kCy = 180;
constexpr int kBandH = 60;          // 6 horizontal bands: 360*60*2 = 43.2 KB (fits comfortably on ESP32-C3)
constexpr uint8_t kSpriteDepth = 16; // Full RGB565 color depth on 2.1" display
constexpr bool kPanelInvert = false;
#else
using ActivePanel = lgfx::Panel_GC9A01;
constexpr int kScreenW = 240;
constexpr int kScreenH = 240;
constexpr int kCx = 120;
constexpr int kCy = 120;
constexpr int kBandH = 240;         // Single full-frame buffer: 240*240*1 = 57.6 KB
constexpr uint8_t kSpriteDepth = 8;
constexpr bool kPanelInvert = true;
#endif

class LGFX : public lgfx::LGFX_Device {
  ActivePanel     _panel_instance;
  lgfx::Bus_SPI   _bus_instance;
  lgfx::Light_PWM _light_instance;

public:
  LGFX() {
    {
      auto cfg = _bus_instance.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read = 20000000;
      cfg.spi_3wire = true;
      cfg.use_lock = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = TFT_SCLK_PIN;
      cfg.pin_mosi = TFT_MOSI_PIN;
      cfg.pin_miso = -1;
      cfg.pin_dc = TFT_DC_PIN;
      _bus_instance.config(cfg);
      _panel_instance.setBus(&_bus_instance);
    }
    {
      auto cfg = _panel_instance.config();
      cfg.pin_cs = TFT_CS_PIN;
      cfg.pin_rst = TFT_RST_PIN;
      cfg.pin_busy = -1;
      cfg.panel_width = kScreenW;
      cfg.panel_height = kScreenH;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.offset_rotation = 0;
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits = 1;
      cfg.readable = false;
      cfg.invert = kPanelInvert;
      cfg.rgb_order = false;
      cfg.dlen_16bit = false;
      cfg.bus_shared = false;
      _panel_instance.config(cfg);
    }
    {
      auto cfg = _light_instance.config();
      cfg.pin_bl = BACKLIGHT_PIN;
      cfg.invert = false;
      cfg.freq = 5000;
      cfg.pwm_channel = 0;
      _light_instance.config(cfg);
      _panel_instance.setLight(&_light_instance);
    }
    setPanel(&_panel_instance);
  }
};

LGFX tft;
LGFX_Sprite rawSpr(&tft);
bool spriteReady = false;
int16_t screenOffsetX = 0;
int16_t screenOffsetY = 0;

// Banded sprite wrapper: renders seamlessly into either a full 240x240 sprite
// or 60px horizontal strips on the 360x360 GC9B72 so heap stays low for Wi-Fi/TLS.
class BandedCanvas {
public:
  explicit BandedCanvas(LGFX_Sprite& s) : _s(s) {}

  void setBandY(int y) { _bandY = y; }
  void fillSprite(uint16_t col) { _s.fillSprite(col); }
  void setFont(const lgfx::IFont* font) { _s.setFont(font); }
  void setTextDatum(uint8_t datum) { _s.setTextDatum(datum); }
  void setTextColor(uint16_t fg, uint16_t bg) { _s.setTextColor(fg, bg); }
  void setTextSize(float sx, float sy = 0.0f) { _s.setTextSize(sx, sy); }
  int32_t textWidth(const char* text) { return _s.textWidth(text); }

  void drawString(const char* text, int32_t x, int32_t y) {
    _s.drawString(text, x, y - _bandY);
  }
  void drawPixel(int32_t x, int32_t y, uint16_t col) {
    _s.drawPixel(x, y - _bandY, col);
  }
  void drawLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t col) {
    _s.drawLine(x0, y0 - _bandY, x1, y1 - _bandY, col);
  }
  void drawFastHLine(int32_t x, int32_t y, int32_t w, uint16_t col) {
    _s.drawFastHLine(x, y - _bandY, w, col);
  }
  void drawFastVLine(int32_t x, int32_t y, int32_t h, uint16_t col) {
    _s.drawFastVLine(x, y - _bandY, h, col);
  }
  void drawCircle(int32_t x, int32_t y, int32_t r, uint16_t col) {
    _s.drawCircle(x, y - _bandY, r, col);
  }
  void fillCircle(int32_t x, int32_t y, int32_t r, uint16_t col) {
    _s.fillCircle(x, y - _bandY, r, col);
  }
  void drawRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t col) {
    _s.drawRoundRect(x, y - _bandY, w, h, r, col);
  }
  void fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t col) {
    _s.fillRoundRect(x, y - _bandY, w, h, r, col);
  }
  void fillTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                    int32_t x2, int32_t y2, uint16_t col) {
    _s.fillTriangle(x0, y0 - _bandY, x1, y1 - _bandY, x2, y2 - _bandY, col);
  }
  void fillArc(int32_t x, int32_t y, int32_t r0, int32_t r1,
               float angle0, float angle1, uint16_t col) {
    _s.fillArc(x, y - _bandY, r0, r1, angle0, angle1, col);
  }

private:
  LGFX_Sprite& _s;
  int _bandY = 0;
};

BandedCanvas spr(rawSpr);

// Palette tuned for clean 8-bit (RGB332) & 16-bit (RGB565) rendering
constexpr uint16_t COL_BG         = 0x0000; // Pure black
constexpr uint16_t COL_PANEL      = 0x012A; // Deep midnight blue (0, 36, 85)
constexpr uint16_t COL_PANEL_EDGE = 0x224A; // Slate blue border (36, 73, 85)
constexpr uint16_t COL_RING_DIM   = 0x224A; // Dark slate ring
constexpr uint16_t COL_RADAR_DIM  = 0x024A; // Subtle radar teal-blue
constexpr uint16_t COL_CYAN       = 0x07FF; // Bright cyan
constexpr uint16_t COL_TEAL       = 0x04B5; // Muted teal
constexpr uint16_t COL_AMBER      = 0xFD20; // Warm amber / gold
constexpr uint16_t COL_SKY        = 0x5E5F; // Sky blue
constexpr uint16_t COL_SUN        = 0xFFE0; // Bright yellow
constexpr uint16_t COL_CLOUD      = 0xDEFB; // Bright silver-white
constexpr uint16_t COL_CLOUD_DIM  = 0x9CD3; // Soft cloud shadow
constexpr uint16_t COL_RAIN       = 0x3DDF; // Rain blue
constexpr uint16_t COL_MUTED      = 0x9492; // Mid neutral gray
constexpr uint16_t COL_WHITE      = 0xFFFF; // Pure white
constexpr uint16_t COL_GREEN      = 0x07E0; // Bright green
constexpr uint16_t COL_RED        = 0xF800; // Red

constexpr float kDegToRad = 0.0174532925f;

void drawText(const char* text, int32_t x, int32_t y, const lgfx::IFont* font) {
  spr.setFont(font);
  spr.drawString(text, x, y);
}

// 0 deg = 12 o'clock, clockwise
void polarToXY(int cx, int cy, float r, float deg, int& x, int& y) {
  float rad = deg * kDegToRad;
  x = cx + static_cast<int>(roundf(r * sinf(rad)));
  y = cy - static_cast<int>(roundf(r * cosf(rad)));
}

enum class ScreenMode : uint8_t {
  NONE = 0,
  BOOT,
  PORTAL,
  OTA,
  CLOCK,
  FLIGHT
};

ScreenMode activeScreen = ScreenMode::NONE;

void clearOffsetBorders() {
  if (screenOffsetX > 0) {
    tft.fillRect(0, 0, screenOffsetX, kScreenH, COL_BG);
  } else if (screenOffsetX < 0) {
    tft.fillRect(kScreenW + screenOffsetX, 0, -screenOffsetX, kScreenH, COL_BG);
  }
  if (screenOffsetY > 0) {
    tft.fillRect(0, 0, kScreenW, screenOffsetY, COL_BG);
  } else if (screenOffsetY < 0) {
    tft.fillRect(0, kScreenH + screenOffsetY, kScreenW, -screenOffsetY, COL_BG);
  }
}

template <typename DrawFn>
void renderFrame(DrawFn&& drawFn) {
  if (!spriteReady) return;
  tft.startWrite();
  clearOffsetBorders();
  for (int bandY = 0; bandY < kScreenH; bandY += kBandH) {
    spr.setBandY(bandY);
    spr.setTextSize(1.0f);
    spr.fillSprite(COL_BG);
    drawFn();
    rawSpr.pushSprite(screenOffsetX, bandY + screenOffsetY);
    tft.waitDMA();
  }
  tft.endWrite();
}

void drawThickArc(int cx, int cy, float r, float startDeg, float endDeg,
                  uint16_t color, int thickness) {
  if (endDeg <= startDeg) return;
  int rIn = static_cast<int>(r) - thickness / 2;
  int rOut = rIn + thickness - 1;
  if (rIn < 0) rIn = 0;
  // LovyanGFX fillArc uses 0 deg = 3 o'clock, clockwise; our convention is 0 deg = 12 o'clock.
  spr.fillArc(cx, cy, rOut, rIn, startDeg + 270.0f, endDeg + 270.0f, color);
}

void drawDialTicks(int cx, int cy, float innerR, float outerR,
                   uint16_t majorCol, uint16_t minorCol) {
  struct TickCoord {
    int16_t x1, y1, x2, y2;
    int16_t x1b, y1b, x2b, y2b;
    uint8_t kind; // 0 = minute dot, 1 = hour tick, 2 = cardinal tick
  };
  static TickCoord ticks[60];
  static bool ticksReady = false;

  if (!ticksReady) {
    for (int i = 0; i < 60; ++i) {
      float deg = i * 6.0f;
      bool isCardinal = (i % 15 == 0);
      bool isHour = (i % 5 == 0);
      if (!isHour) {
        int mx, my;
        polarToXY(cx, cy, outerR - 1.5f, deg, mx, my);
        ticks[i].x1 = static_cast<int16_t>(mx);
        ticks[i].y1 = static_cast<int16_t>(my);
        ticks[i].kind = 0;
        continue;
      }
      float r1 = isCardinal ? (innerR - 4.0f) : innerR;
      int x1, y1, x2, y2;
      polarToXY(cx, cy, r1, deg, x1, y1);
      polarToXY(cx, cy, outerR, deg, x2, y2);
      ticks[i].x1 = static_cast<int16_t>(x1);
      ticks[i].y1 = static_cast<int16_t>(y1);
      ticks[i].x2 = static_cast<int16_t>(x2);
      ticks[i].y2 = static_cast<int16_t>(y2);
      ticks[i].kind = isCardinal ? 2 : 1;
      if (isCardinal) {
        int x1b, y1b, x2b, y2b;
        polarToXY(cx, cy, r1, deg + 0.6f, x1b, y1b);
        polarToXY(cx, cy, outerR, deg + 0.6f, x2b, y2b);
        ticks[i].x1b = static_cast<int16_t>(x1b);
        ticks[i].y1b = static_cast<int16_t>(y1b);
        ticks[i].x2b = static_cast<int16_t>(x2b);
        ticks[i].y2b = static_cast<int16_t>(y2b);
      }
    }
    ticksReady = true;
  }

  for (int i = 0; i < 60; ++i) {
    const TickCoord& t = ticks[i];
    if (t.kind == 0) {
      spr.drawPixel(t.x1, t.y1, minorCol);
#ifdef DISPLAY_GC9B72
      spr.drawPixel(t.x1 + 1, t.y1, minorCol);
#endif
    } else if (t.kind == 1) {
      spr.drawLine(t.x1, t.y1, t.x2, t.y2, minorCol);
    } else {
      spr.drawLine(t.x1, t.y1, t.x2, t.y2, majorCol);
      spr.drawLine(t.x1b, t.y1b, t.x2b, t.y2b, majorCol);
    }
  }
}

// Vector airplane silhouette pointing along angleDeg (0 = up / 12 o'clock)
void drawPlaneIcon(int cx, int cy, float scale, float angleDeg, uint16_t color) {
  float rad = angleDeg * kDegToRad;
  float s = sinf(rad);
  float c = cosf(rad);
  auto pt = [&](float lx, float ly, int& ox, int& oy) {
    float rx = lx * c - ly * s;
    float ry = lx * s + ly * c;
    ox = cx + static_cast<int>(roundf(rx * scale));
    oy = cy + static_cast<int>(roundf(ry * scale));
  };

  int nX, nY, tX, tY;
  pt(0.0f, -10.0f, nX, nY);
  pt(0.0f, 9.0f, tX, tY);

  // Main swept wings
  int lwX, lwY, rwX, rwY, wcX, wcY, wfX, wfY;
  pt(-9.5f, 2.5f, lwX, lwY);
  pt(9.5f, 2.5f, rwX, rwY);
  pt(0.0f, -3.5f, wfX, wfY);
  pt(0.0f, 1.5f, wcX, wcY);
  spr.fillTriangle(wfX, wfY, lwX, lwY, wcX, wcY, color);
  spr.fillTriangle(wfX, wfY, rwX, rwY, wcX, wcY, color);

  // Tailplane
  int ltX, ltY, rtX, rtY, tcX, tcY;
  pt(-4.5f, 8.5f, ltX, ltY);
  pt(4.5f, 8.5f, rtX, rtY);
  pt(0.0f, 5.5f, tcX, tcY);
  spr.fillTriangle(tcX, tcY, ltX, ltY, tX, tY, color);
  spr.fillTriangle(tcX, tcY, rtX, rtY, tX, tY, color);

  // Fuselage
  int fL1, fL2, fR1, fR2;
  pt(-1.3f, -4.0f, fL1, fL2);
  pt(1.3f, -4.0f, fR1, fR2);
  spr.fillTriangle(nX, nY, fL1, fL2, fR1, fR2, color);
  spr.drawLine(nX, nY, tX, tY, color);
  int c1x, c1y, c2x, c2y;
  pt(-0.8f, 0.0f, c1x, c1y);
  pt(0.8f, 0.0f, c2x, c2y);
  spr.drawLine(nX, nY, c1x, c1y, color);
  spr.drawLine(nX, nY, c2x, c2y, color);
  spr.drawLine(c1x, c1y, tX, tY, color);
  spr.drawLine(c2x, c2y, tX, tY, color);
}

void drawSun(int cx, int cy, int r) {
  spr.fillCircle(cx, cy, r + 2, COL_AMBER);
  spr.fillCircle(cx, cy, r, COL_SUN);
  for (int i = 0; i < 8; ++i) {
    float a = i * 45.0f;
    int x1, y1, x2, y2;
    polarToXY(cx, cy, r + 4, a, x1, y1);
    polarToXY(cx, cy, r + 7, a, x2, y2);
    spr.drawLine(x1, y1, x2, y2, COL_SUN);
  }
}

void drawMoon(int cx, int cy, int r, uint16_t bgColor) {
  spr.fillCircle(cx, cy, r, COL_SUN);
  spr.fillCircle(cx + r / 2, cy - r / 4, r - 2, bgColor);
}

void drawCloud(int cx, int cy, uint16_t topCol, uint16_t baseCol, float scale = 1.0f) {
  auto s = [scale](float v) { return static_cast<int>(roundf(v * scale)); };
  spr.fillCircle(cx + s(-8), cy + s(2), s(7), baseCol);
  spr.fillCircle(cx + s(9), cy + s(2), s(7), baseCol);
  spr.fillRoundRect(cx + s(-15), cy + s(2), s(31), s(8), s(4), baseCol);

  spr.fillCircle(cx + s(-7), cy + s(1), s(7), topCol);
  spr.fillCircle(cx + s(1), cy + s(-4), s(9), topCol);
  spr.fillCircle(cx + s(9), cy + s(1), s(6), topCol);
  spr.fillRoundRect(cx + s(-14), cy + s(1), s(29), s(7), s(3), topCol);
}

void drawWeatherIcon(int cx, int cy, int code, bool isDay, uint16_t bgColor, float scale = 1.0f) {
  auto s = [scale](float v) { return static_cast<int>(roundf(v * scale)); };
  if (code == 0 || code == 1) {
    if (isDay) drawSun(cx, cy, s(9));
    else drawMoon(cx, cy, s(10), bgColor);
    return;
  }
  if (code == 2) {
    if (isDay) drawSun(cx + s(-7), cy + s(-6), s(6));
    else drawMoon(cx + s(-7), cy + s(-6), s(6), bgColor);
    drawCloud(cx + s(3), cy + s(4), COL_CLOUD, COL_CLOUD_DIM, scale);
    return;
  }
  if (code == 3) {
    drawCloud(cx, cy, COL_CLOUD, COL_CLOUD_DIM, scale);
    return;
  }
  if (code == 45 || code == 48) {
    drawCloud(cx, cy + s(-4), COL_CLOUD_DIM, COL_MUTED, scale);
    spr.drawFastHLine(cx + s(-13), cy + s(9), s(26), COL_CLOUD);
    spr.drawFastHLine(cx + s(-9), cy + s(13), s(18), COL_MUTED);
    return;
  }
  if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) {
    drawCloud(cx, cy + s(-5), COL_CLOUD, COL_CLOUD_DIM, scale);
    for (int dx = -8; dx <= 8; dx += 8) {
      spr.drawLine(cx + s(dx), cy + s(7), cx + s(dx - 3), cy + s(14), COL_RAIN);
      spr.drawLine(cx + s(dx) + 1, cy + s(7), cx + s(dx - 2), cy + s(14), COL_SKY);
    }
    return;
  }
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
    drawCloud(cx, cy + s(-5), COL_CLOUD, COL_CLOUD_DIM, scale);
    const int sx[3] = {-8, 0, 8};
    const int sy[3] = {10, 14, 10};
    for (int i = 0; i < 3; ++i) {
      spr.drawFastHLine(cx + s(sx[i]) - 2, cy + s(sy[i]), 5, COL_WHITE);
      spr.drawFastVLine(cx + s(sx[i]), cy + s(sy[i]) - 2, 5, COL_WHITE);
    }
    return;
  }
  if (code >= 95) {
    drawCloud(cx, cy + s(-5), COL_CLOUD_DIM, COL_MUTED, scale);
    spr.fillTriangle(cx + s(2), cy + s(5), cx + s(-4), cy + s(13), cx + s(1), cy + s(13), COL_SUN);
    spr.fillTriangle(cx + s(1), cy + s(11), cx + s(-2), cy + s(19), cx + s(5), cy + s(11), COL_SUN);
    return;
  }
  drawCloud(cx, cy, COL_CLOUD, COL_CLOUD_DIM, scale);
}

void drawWifiIcon(int cx, int cy, bool ok) {
  uint16_t col = ok ? COL_GREEN : COL_RED;
  spr.fillCircle(cx, cy + 3, 2, col);
  drawThickArc(cx, cy + 3, 6.0f, -45.0f, 45.0f, col, 1);
  drawThickArc(cx, cy + 3, 10.0f, -45.0f, 45.0f, ok ? COL_TEAL : COL_RED, 1);
  if (!ok) {
    spr.drawLine(cx - 6, cy - 5, cx + 6, cy + 5, COL_RED);
  }
}

void drawTempWithDegree(int x, int y, float temp, bool useFahrenheit, uint16_t color,
                        uint16_t bgColor, const lgfx::IFont* font, int degRadius = 3) {
  char numBuf[12];
  snprintf(numBuf, sizeof(numBuf), "%.0f", temp);
  spr.setFont(font);
  spr.setTextDatum(lgfx::middle_left);
  spr.setTextColor(color, bgColor);
  spr.drawString(numBuf, x, y);

  int numW = spr.textWidth(numBuf);
  int degX = x + numW + degRadius + 2;
  int degY = y - (degRadius * 2 + 1);
  spr.drawCircle(degX, degY, degRadius, color);

  char unitBuf[2] = {useFahrenheit ? 'F' : 'C', '\0'};
  spr.drawString(unitBuf, degX + degRadius + 4, y);
}

const char* cardinalDir(float deg) {
  static const char* dirs[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  int idx = static_cast<int>(roundf(deg / 45.0f)) % 8;
  if (idx < 0) idx += 8;
  return dirs[idx];
}

void formatThousands(int32_t val, char* out, size_t outSize) {
  if (val < 1000 && val > -1000) {
    snprintf(out, outSize, "%ld", static_cast<long>(val));
    return;
  }
  long absVal = labs(val);
  long thousands = absVal / 1000;
  long rem = absVal % 1000;
  snprintf(out, outSize, "%s%ld,%03ld", val < 0 ? "-" : "", thousands, rem);
}

} // namespace

namespace Display {

void init(uint8_t brightness) {
  gpio_hold_dis(static_cast<gpio_num_t>(BACKLIGHT_PIN));
  tft.init();
  tft.setRotation(0);
  tft.setBrightness(brightness);
  tft.fillScreen(COL_BG);

  rawSpr.setColorDepth(kSpriteDepth);
  spriteReady = (rawSpr.createSprite(kScreenW, kBandH) != nullptr);
}

void setBrightness(uint8_t brightness) {
  tft.setBrightness(brightness);
}

void setOffset(int8_t offsetX, int8_t offsetY) {
  int16_t nx = clampDisplayOffset(offsetX);
  int16_t ny = clampDisplayOffset(offsetY);
  if (nx == screenOffsetX && ny == screenOffsetY) {
    return;
  }
  screenOffsetX = nx;
  screenOffsetY = ny;
  if (spriteReady && activeScreen != ScreenMode::NONE) {
#ifdef DISPLAY_GC9B72
    // Banded buffer only holds the last strip; mark dirty so next tick redraws cleanly.
    activeScreen = ScreenMode::NONE;
#else
    tft.startWrite();
    clearOffsetBorders();
    rawSpr.pushSprite(screenOffsetX, screenOffsetY);
    tft.endWrite();
#endif
  }
}

void sleep() {
  tft.setBrightness(0);
  tft.fillScreen(COL_BG);
  tft.sleep();
  pinMode(BACKLIGHT_PIN, OUTPUT);
  digitalWrite(BACKLIGHT_PIN, LOW);
  gpio_hold_en(static_cast<gpio_num_t>(BACKLIGHT_PIN));
  gpio_deep_sleep_hold_en();
}

void showBootScreen(const char* statusLine) {
  activeScreen = ScreenMode::BOOT;
  if (!spriteReady) {
    tft.fillScreen(COL_BG);
    tft.setTextColor(COL_CYAN, COL_BG);
    tft.setTextDatum(lgfx::middle_center);
    tft.setFont(&fonts::Font4);
    tft.drawString("FLIGHT CLOCK", kCx, kCy - 15);
    tft.setTextColor(COL_WHITE, COL_BG);
    tft.setFont(&fonts::Font2);
    tft.drawString(statusLine, kCx, kCy + 18);
    return;
  }

  renderFrame([&]() {
#ifdef DISPLAY_GC9B72
    spr.drawCircle(kCx, kCy, 174, COL_RING_DIM);
    spr.drawCircle(kCx, kCy, 166, COL_TEAL);
    spr.drawCircle(kCx, kCy, 124, COL_RADAR_DIM);

    drawPlaneIcon(kCx, 102, 2.1f, 45.0f, COL_AMBER);

    spr.setTextDatum(lgfx::middle_center);
    spr.setTextColor(COL_WHITE, COL_BG);
    drawText("FLIGHT CLOCK", kCx, 168, &fonts::Font4);

    spr.fillRoundRect(74, 206, 212, 34, 17, COL_PANEL);
    spr.drawRoundRect(74, 206, 212, 34, 17, COL_PANEL_EDGE);
    spr.setTextColor(COL_CYAN, COL_PANEL);
    drawText(statusLine, kCx, 223, &fonts::Font2);

    spr.setTextColor(COL_MUTED, COL_BG);
    drawText("2.1\" GC9B72  |  v" FW_VERSION, kCx, 274, &fonts::Font2);
#else
    spr.drawCircle(kCx, kCy, 115, COL_RING_DIM);
    spr.drawCircle(kCx, kCy, 110, COL_TEAL);
    spr.drawCircle(kCx, kCy, 82, COL_RADAR_DIM);

    drawPlaneIcon(kCx, 72, 1.4f, 45.0f, COL_AMBER);

    spr.setTextDatum(lgfx::middle_center);
    spr.setTextColor(COL_WHITE, COL_BG);
    drawText("FLIGHT CLOCK", kCx, 114, &fonts::Font4);

    spr.fillRoundRect(46, 140, 148, 26, 13, COL_PANEL);
    spr.drawRoundRect(46, 140, 148, 26, 13, COL_PANEL_EDGE);
    spr.setTextColor(COL_CYAN, COL_PANEL);
    drawText(statusLine, kCx, 153, &fonts::Font2);

    spr.setTextColor(COL_MUTED, COL_BG);
    drawText("v" FW_VERSION, kCx, 184, &fonts::Font0);
#endif
  });
}

void showPortalScreen(const char* apSsid, const char* apIp) {
  if (!spriteReady) return;
  activeScreen = ScreenMode::PORTAL;

  renderFrame([&]() {
#ifdef DISPLAY_GC9B72
    spr.drawCircle(kCx, kCy, 174, COL_AMBER);
    spr.drawCircle(kCx, kCy, 168, COL_PANEL_EDGE);

    spr.fillRoundRect(102, 44, 156, 30, 15, COL_AMBER);
    spr.setTextDatum(lgfx::middle_center);
    spr.setTextColor(COL_BG, COL_AMBER);
    drawText("SETUP MODE", kCx, 59, &fonts::Font2);

    // Step 1 card
    spr.fillRoundRect(48, 96, 264, 78, 14, COL_PANEL);
    spr.drawRoundRect(48, 96, 264, 78, 14, COL_PANEL_EDGE);
    spr.setTextColor(COL_MUTED, COL_PANEL);
    drawText("1. JOIN WI-FI NETWORK", kCx, 116, &fonts::Font2);
    spr.setTextColor(COL_WHITE, COL_PANEL);
    drawText(apSsid, kCx, 148, &fonts::Font4);

    // Step 2 card
    spr.fillRoundRect(48, 190, 264, 78, 14, COL_PANEL);
    spr.drawRoundRect(48, 190, 264, 78, 14, COL_PANEL_EDGE);
    spr.setTextColor(COL_MUTED, COL_PANEL);
    drawText("2. OPEN IN BROWSER", kCx, 210, &fonts::Font2);
    spr.setTextColor(COL_CYAN, COL_PANEL);
    drawText(apIp, kCx, 242, &fonts::Font4);

    spr.setTextColor(COL_MUTED, COL_BG);
    drawText("Captive portal opens automatically", kCx, 298, &fonts::Font2);
#else
    spr.drawCircle(kCx, kCy, 115, COL_AMBER);
    spr.drawCircle(kCx, kCy, 112, COL_PANEL_EDGE);

    spr.fillRoundRect(58, 32, 124, 24, 12, COL_AMBER);
    spr.setTextDatum(lgfx::middle_center);
    spr.setTextColor(COL_BG, COL_AMBER);
    drawText("SETUP MODE", kCx, 44, &fonts::Font2);

    // Step 1 card
    spr.fillRoundRect(28, 70, 184, 54, 10, COL_PANEL);
    spr.drawRoundRect(28, 70, 184, 54, 10, COL_PANEL_EDGE);
    spr.setTextColor(COL_MUTED, COL_PANEL);
    drawText("1. JOIN WI-FI", kCx, 84, &fonts::Font2);
    spr.setTextColor(COL_WHITE, COL_PANEL);
    drawText(apSsid, kCx, 106, &fonts::Font2);

    // Step 2 card
    spr.fillRoundRect(28, 134, 184, 56, 10, COL_PANEL);
    spr.drawRoundRect(28, 134, 184, 56, 10, COL_PANEL_EDGE);
    spr.setTextColor(COL_MUTED, COL_PANEL);
    drawText("2. OPEN BROWSER", kCx, 148, &fonts::Font2);
    spr.setTextColor(COL_CYAN, COL_PANEL);
    drawText(apIp, kCx, 171, &fonts::Font4);
#endif
  });
}

void showOtaScreen(uint8_t percent, const char* statusLine) {
  activeScreen = ScreenMode::OTA;
  if (percent > 100) percent = 100;

  if (!spriteReady) {
    tft.fillScreen(COL_BG);
    tft.setTextDatum(lgfx::middle_center);
    tft.setTextColor(COL_CYAN, COL_BG);
    tft.setFont(&fonts::Font4);
    char pctBuf[8];
    snprintf(pctBuf, sizeof(pctBuf), "%u%%", static_cast<unsigned>(percent));
    tft.drawString(pctBuf, kCx, kCy - 10);
    tft.setTextColor(COL_WHITE, COL_BG);
    tft.setFont(&fonts::Font2);
    tft.drawString(statusLine, kCx, kCy + 25);
    return;
  }

  char pctBuf[8];
  snprintf(pctBuf, sizeof(pctBuf), "%u%%", static_cast<unsigned>(percent));

  renderFrame([&]() {
#ifdef DISPLAY_GC9B72
    spr.drawCircle(kCx, kCy, 174, COL_RING_DIM);
    spr.drawCircle(kCx, kCy, 160, COL_RADAR_DIM);
    if (percent > 0) {
      drawThickArc(kCx, kCy, 167.0f, 0.0f, static_cast<float>(percent) * 3.6f, COL_CYAN, 11);
    }

    spr.fillRoundRect(104, 68, 152, 30, 15, COL_PANEL);
    spr.drawRoundRect(104, 68, 152, 30, 15, COL_PANEL_EDGE);
    spr.setTextDatum(lgfx::middle_center);
    spr.setTextColor(COL_AMBER, COL_PANEL);
    drawText("OTA UPDATE", kCx, 83, &fonts::Font2);

    spr.setTextColor(COL_WHITE, COL_BG);
    drawText(pctBuf, kCx, 174, &fonts::Font6);

    spr.fillRoundRect(68, 246, 224, 34, 17, COL_PANEL);
    spr.drawRoundRect(68, 246, 224, 34, 17, COL_PANEL_EDGE);
    spr.setTextColor(COL_CYAN, COL_PANEL);
    drawText(statusLine, kCx, 263, &fonts::Font2);
#else
    spr.drawCircle(kCx, kCy, 115, COL_RING_DIM);
    spr.drawCircle(kCx, kCy, 107, COL_RADAR_DIM);
    if (percent > 0) {
      drawThickArc(kCx, kCy, 111.0f, 0.0f, static_cast<float>(percent) * 3.6f, COL_CYAN, 7);
    }

    spr.fillRoundRect(64, 42, 112, 24, 12, COL_PANEL);
    spr.drawRoundRect(64, 42, 112, 24, 12, COL_PANEL_EDGE);
    spr.setTextDatum(lgfx::middle_center);
    spr.setTextColor(COL_AMBER, COL_PANEL);
    drawText("OTA UPDATE", kCx, 54, &fonts::Font2);

    spr.setTextColor(COL_WHITE, COL_BG);
    drawText(pctBuf, kCx, 116, &fonts::Font4);

    spr.fillRoundRect(42, 162, 156, 26, 13, COL_PANEL);
    spr.drawRoundRect(42, 162, 156, 26, 13, COL_PANEL_EDGE);
    spr.setTextColor(COL_CYAN, COL_PANEL);
    drawText(statusLine, kCx, 175, &fonts::Font2);
#endif
  });
}

void renderClockWeather(const AppConfig& cfg,
                        const WeatherData& weather,
                        bool wifiOk,
                        bool timeSynced,
                        const char* ipStr) {
  if (!spriteReady) return;

  struct tm timeinfo = {};
  bool hasTime = timeSynced && getLocalTime(&timeinfo, 10);

  static int lastMin = -1;
  static int lastHour = -1;
  static int lastMday = -1;
  static bool lastHasTime = false;
  static bool lastWifiOk = false;
  static bool lastLocConfigured = false;
  static bool lastUse24h = true;
  static bool lastUseF = false;
  static bool lastWeatherValid = false;
  static unsigned long lastWeatherUpdatedMs = 0;

  bool staticStateSame = (activeScreen == ScreenMode::CLOCK) &&
                         (hasTime == lastHasTime) &&
                         (wifiOk == lastWifiOk) &&
                         (cfg.locationConfigured == lastLocConfigured) &&
                         (cfg.use24Hour == lastUse24h) &&
                         (cfg.useFahrenheit == lastUseF) &&
                         (weather.valid == lastWeatherValid) &&
                         (weather.updatedAtMs == lastWeatherUpdatedMs);

  if (staticStateSame &&
      (!hasTime || (timeinfo.tm_min == lastMin &&
                    timeinfo.tm_hour == lastHour &&
                    timeinfo.tm_mday == lastMday))) {
    return;
  }

  activeScreen = ScreenMode::CLOCK;
  lastHasTime = hasTime;
  lastWifiOk = wifiOk;
  lastLocConfigured = cfg.locationConfigured;
  lastUse24h = cfg.use24Hour;
  lastUseF = cfg.useFahrenheit;
  lastWeatherValid = weather.valid;
  lastWeatherUpdatedMs = weather.updatedAtMs;
  if (hasTime) {
    lastMin = timeinfo.tm_min;
    lastHour = timeinfo.tm_hour;
    lastMday = timeinfo.tm_mday;
  }

  renderFrame([&]() {
#ifdef DISPLAY_GC9B72
    // Outer precision bezel & 60-tick dial (360x360)
    spr.drawCircle(kCx, kCy, 175, COL_RING_DIM);
    spr.drawCircle(kCx, kCy, 161, COL_RADAR_DIM);
    drawDialTicks(kCx, kCy, 166.0f, 176.0f, COL_TEAL, COL_RING_DIM);

    if (hasTime) {
      // Top date pill
      char dateBuf[32];
      strftime(dateBuf, sizeof(dateBuf), "%a %d %b", &timeinfo);
      for (int i = 0; dateBuf[i]; ++i) {
        dateBuf[i] = toupper(static_cast<unsigned char>(dateBuf[i]));
      }
      spr.fillRoundRect(104, 36, 152, 28, 14, COL_PANEL);
      spr.drawRoundRect(104, 36, 152, 28, 14, COL_PANEL_EDGE);
      spr.setTextDatum(lgfx::middle_center);
      spr.setTextColor(COL_SKY, COL_PANEL);
      drawText(dateBuf, kCx, 50, &fonts::Font2);

      // Large hero digital time using Font8 (75px tall crisp digits)
      char timeBuf[12];
      if (cfg.use24Hour) {
        snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min);
        spr.setTextColor(COL_WHITE, COL_BG);
        drawText(timeBuf, kCx, 118, &fonts::Font8);
      } else {
        int hr12 = timeinfo.tm_hour % 12;
        if (hr12 == 0) hr12 = 12;
        snprintf(timeBuf, sizeof(timeBuf), "%d:%02d", hr12, timeinfo.tm_min);
        spr.setFont(&fonts::Font8);
        int timeW = spr.textWidth(timeBuf);
        int pillW = 40;
        int gap = 8;
        int totalW = timeW + gap + pillW;
        int startX = kCx - totalW / 2;
        spr.setTextDatum(lgfx::middle_left);
        spr.setTextColor(COL_WHITE, COL_BG);
        drawText(timeBuf, startX, 118, &fonts::Font8);

        int pillX = startX + timeW + gap;
        spr.fillRoundRect(pillX, 105, pillW, 26, 7, COL_PANEL);
        spr.drawRoundRect(pillX, 105, pillW, 26, 7, COL_TEAL);
        spr.setTextDatum(lgfx::middle_center);
        spr.setTextColor(COL_CYAN, COL_PANEL);
        drawText(timeinfo.tm_hour >= 12 ? "PM" : "AM", pillX + pillW / 2, 118, &fonts::Font2);
      }
    } else {
      spr.setTextDatum(lgfx::middle_center);
      spr.setTextColor(COL_MUTED, COL_BG);
      drawText("SYNCING TIME...", kCx, 118, &fonts::Font4);
    }

    // Expanded Weather Card (260 x 122, stays cleanly inside the circular bezel)
    spr.fillRoundRect(50, 172, 260, 122, 16, COL_PANEL);
    spr.drawRoundRect(50, 172, 260, 122, 16, COL_PANEL_EDGE);

    if (!cfg.locationConfigured) {
      spr.setTextDatum(lgfx::middle_center);
      spr.setTextColor(COL_AMBER, COL_PANEL);
      drawText("Set GPS Location in Web UI", kCx, 214, &fonts::Font2);
      spr.setTextColor(COL_CYAN, COL_PANEL);
      drawText(ipStr && ipStr[0] ? ipStr : "flightclock.local", kCx, 248, &fonts::Font4);
    } else if (weather.valid) {
      drawWeatherIcon(96, 212, weather.weatherCode, weather.isDay, COL_PANEL, 1.4f);

      float temp = cfg.useFahrenheit ? (weather.tempC * 9.0f / 5.0f + 32.0f) : weather.tempC;
      drawTempWithDegree(146, 198, temp, cfg.useFahrenheit, COL_WHITE, COL_PANEL, &fonts::Font4, 4);

      spr.setTextDatum(lgfx::middle_left);
      spr.setTextColor(COL_SKY, COL_PANEL);
      drawText(Weather::describeCode(weather.weatherCode), 146, 228, &fonts::Font2);

      // Divider & 3-column metrics strip (HIGH / LOW / HUMIDITY)
      spr.drawFastHLine(64, 246, 232, COL_PANEL_EDGE);
      spr.drawFastVLine(142, 252, 34, COL_PANEL_EDGE);
      spr.drawFastVLine(218, 252, 34, COL_PANEL_EDGE);

      float tMin = cfg.useFahrenheit ? (weather.tempMinC * 9.0f / 5.0f + 32.0f) : weather.tempMinC;
      float tMax = cfg.useFahrenheit ? (weather.tempMaxC * 9.0f / 5.0f + 32.0f) : weather.tempMaxC;

      char hiBuf[16], loBuf[16], rhBuf[16];
      snprintf(hiBuf, sizeof(hiBuf), "%.0f%c", tMax, cfg.useFahrenheit ? 'F' : 'C');
      snprintf(loBuf, sizeof(loBuf), "%.0f%c", tMin, cfg.useFahrenheit ? 'F' : 'C');
      snprintf(rhBuf, sizeof(rhBuf), "%d%%", weather.humidity);

      spr.setTextDatum(lgfx::middle_center);
      spr.setTextColor(COL_MUTED, COL_PANEL);
      drawText("HIGH", 100, 260, &fonts::Font0);
      drawText("LOW", 180, 260, &fonts::Font0);
      drawText("HUMIDITY", 260, 260, &fonts::Font0);

      spr.setTextColor(COL_AMBER, COL_PANEL);
      drawText(hiBuf, 100, 278, &fonts::Font2);
      spr.setTextColor(COL_SKY, COL_PANEL);
      drawText(loBuf, 180, 278, &fonts::Font2);
      spr.setTextColor(COL_CYAN, COL_PANEL);
      drawText(rhBuf, 260, 278, &fonts::Font2);
    } else {
      spr.setTextDatum(lgfx::middle_center);
      spr.setTextColor(COL_MUTED, COL_PANEL);
      drawText("Fetching weather...", kCx, 233, &fonts::Font4);
    }

    // Bottom status bar: centered Wi-Fi icon + version (and IP if available)
    {
      char footBuf[40];
      const lgfx::IFont* footFont = &fonts::Font2;
      if (wifiOk && ipStr && ipStr[0]) {
        snprintf(footBuf, sizeof(footBuf), "v" FW_VERSION " | %s", ipStr);
        footFont = &fonts::Font0;
      } else {
        snprintf(footBuf, sizeof(footBuf), "v" FW_VERSION);
      }
      spr.setFont(footFont);
      int textW = spr.textWidth(footBuf);
      int iconW = 16;
      int gap = 6;
      int startX = kCx - (iconW + gap + textW) / 2;
      drawWifiIcon(startX + iconW / 2, 326, wifiOk);
      spr.setTextDatum(lgfx::middle_left);
      spr.setTextColor(COL_MUTED, COL_BG);
      drawText(footBuf, startX + iconW + gap, 326, footFont);
    }
#else
    // Outer precision bezel & ticks (240x240)
    spr.drawCircle(kCx, kCy, 116, COL_RING_DIM);
    drawDialTicks(kCx, kCy, 110.0f, 117.0f, COL_TEAL, COL_RING_DIM);

    if (hasTime) {
      // Top date pill
      char dateBuf[24];
      strftime(dateBuf, sizeof(dateBuf), "%a %d %b", &timeinfo);
      for (int i = 0; dateBuf[i]; ++i) {
        dateBuf[i] = toupper(static_cast<unsigned char>(dateBuf[i]));
      }
      spr.fillRoundRect(68, 25, 104, 20, 10, COL_PANEL);
      spr.setTextDatum(lgfx::middle_center);
      spr.setTextColor(COL_SKY, COL_PANEL);
      drawText(dateBuf, kCx, 35, &fonts::Font2);

      // Main digital time
      char timeBuf[12];
      if (cfg.use24Hour) {
        snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min);
        spr.setTextColor(COL_WHITE, COL_BG);
        drawText(timeBuf, kCx, 80, &fonts::Font6);
      } else {
        int hr12 = timeinfo.tm_hour % 12;
        if (hr12 == 0) hr12 = 12;
        snprintf(timeBuf, sizeof(timeBuf), "%d:%02d", hr12, timeinfo.tm_min);
        spr.setTextColor(COL_WHITE, COL_BG);
        drawText(timeBuf, 104, 80, &fonts::Font6);

        spr.fillRoundRect(174, 72, 30, 18, 5, COL_PANEL);
        spr.drawRoundRect(174, 72, 30, 18, 5, COL_TEAL);
        spr.setTextColor(COL_CYAN, COL_PANEL);
        drawText(timeinfo.tm_hour >= 12 ? "PM" : "AM", 189, 81, &fonts::Font2);
      }
    } else {
      spr.setTextDatum(lgfx::middle_center);
      spr.setTextColor(COL_MUTED, COL_BG);
      drawText("SYNCING TIME...", kCx, 78, &fonts::Font2);
    }

    // Lower Weather Card
    spr.fillRoundRect(26, 116, 188, 92, 14, COL_PANEL);
    spr.drawRoundRect(26, 116, 188, 92, 14, COL_PANEL_EDGE);

    if (!cfg.locationConfigured) {
      spr.setTextDatum(lgfx::middle_center);
      spr.setTextColor(COL_AMBER, COL_PANEL);
      drawText("Set GPS in Web UI", kCx, 148, &fonts::Font2);
      spr.setTextColor(COL_CYAN, COL_PANEL);
      drawText(ipStr && ipStr[0] ? ipStr : "flightclock.local", kCx, 174, &fonts::Font2);
    } else if (weather.valid) {
      drawWeatherIcon(64, 152, weather.weatherCode, weather.isDay, COL_PANEL);

      float temp = cfg.useFahrenheit ? (weather.tempC * 9.0f / 5.0f + 32.0f) : weather.tempC;
      drawTempWithDegree(100, 140, temp, cfg.useFahrenheit, COL_WHITE, COL_PANEL, &fonts::Font4);

      spr.setTextDatum(lgfx::middle_left);
      spr.setTextColor(COL_SKY, COL_PANEL);
      drawText(Weather::describeCode(weather.weatherCode), 100, 166, &fonts::Font2);

      spr.drawFastHLine(40, 181, 160, COL_PANEL_EDGE);

      float tMin = cfg.useFahrenheit ? (weather.tempMinC * 9.0f / 5.0f + 32.0f) : weather.tempMinC;
      float tMax = cfg.useFahrenheit ? (weather.tempMaxC * 9.0f / 5.0f + 32.0f) : weather.tempMaxC;
      char hiLoBuf[32];
      snprintf(hiLoBuf, sizeof(hiLoBuf), "H:%.0f  L:%.0f  RH:%d%%", tMax, tMin, weather.humidity);
      spr.setTextDatum(lgfx::middle_center);
      spr.setTextColor(COL_MUTED, COL_PANEL);
      drawText(hiLoBuf, kCx, 195, &fonts::Font2);
    } else {
      spr.setTextDatum(lgfx::middle_center);
      spr.setTextColor(COL_MUTED, COL_PANEL);
      drawText("Fetching weather...", kCx, 162, &fonts::Font2);
    }

    // Bottom Wi-Fi icon + firmware version
    drawWifiIcon(96, 222, wifiOk);
    spr.setTextDatum(lgfx::middle_left);
    spr.setTextColor(COL_MUTED, COL_BG);
    drawText("v" FW_VERSION, 108, 222, &fonts::Font0);
#endif
  });
}

void renderFlightScreen(const AppConfig& cfg, const FlightInfo& flight) {
  if (!spriteReady) return;

  static unsigned long lastSeenMs = 0;
  static int32_t lastAltFt = 0;
  static int32_t lastDistTenths = -1;
  static int32_t lastBearingDeg = -1;
  static int lastDisplayIndex = -1;
  static int lastTotalInRange = -1;
  static bool lastAviationUnits = false;
  static bool lastImperialDist = false;
  static int16_t lastCompassHeadingDeg = -1;
  static char lastCallsign[16] = {0};

  int32_t distTenths = static_cast<int32_t>(roundf(flight.distanceKm * 10.0f));
  int32_t bearingInt = static_cast<int32_t>(roundf(flight.bearingDeg));
  int16_t compassHeadingInt = static_cast<int16_t>(normalizeCompassHeading(cfg.compassHeadingDeg));
  if (activeScreen == ScreenMode::FLIGHT &&
      lastSeenMs == flight.lastSeenMs &&
      lastAltFt == flight.altitudeFt &&
      lastDistTenths == distTenths &&
      lastBearingDeg == bearingInt &&
      lastDisplayIndex == flight.displayIndex &&
      lastTotalInRange == flight.totalInRange &&
      lastAviationUnits == cfg.useAviationUnits &&
      lastImperialDist == cfg.useImperialDist &&
      lastCompassHeadingDeg == compassHeadingInt &&
      strncmp(lastCallsign, flight.callsign, sizeof(lastCallsign)) == 0) {
    return;
  }

  activeScreen = ScreenMode::FLIGHT;
  lastSeenMs = flight.lastSeenMs;
  lastAltFt = flight.altitudeFt;
  lastDistTenths = distTenths;
  lastBearingDeg = bearingInt;
  lastDisplayIndex = flight.displayIndex;
  lastTotalInRange = flight.totalInRange;
  lastAviationUnits = cfg.useAviationUnits;
  lastImperialDist = cfg.useImperialDist;
  lastCompassHeadingDeg = compassHeadingInt;
  strlcpy(lastCallsign, flight.callsign, sizeof(lastCallsign));

  const float headingOffset = static_cast<float>(compassHeadingInt);

  renderFrame([&]() {
#ifdef DISPLAY_GC9B72
    // Concentric radar rings (360x360)
    spr.drawCircle(kCx, kCy, 174, COL_RADAR_DIM);
    spr.drawCircle(kCx, kCy, 168, COL_RING_DIM);
    spr.drawCircle(kCx, kCy, 126, COL_RADAR_DIM);

    // 30-degree compass ticks + N/E/S/W markers (rotated so compassHeadingDeg points up)
    const char* cardLabels[4] = {"N", "E", "S", "W"};
    spr.setTextDatum(lgfx::middle_center);
    for (int i = 0; i < 12; ++i) {
      float deg = i * 30.0f - headingOffset;
      bool isCard = (i % 3 == 0);
      int x1, y1, x2, y2;
      polarToXY(kCx, kCy, isCard ? 162.0f : 168.0f, deg, x1, y1);
      polarToXY(kCx, kCy, 175.0f, deg, x2, y2);
      uint16_t tickCol = (i == 0) ? COL_WHITE : (isCard ? COL_TEAL : COL_RING_DIM);
      spr.drawLine(x1, y1, x2, y2, tickCol);
      if (isCard) {
        int lx, ly;
        polarToXY(kCx, kCy, 151.0f, deg, lx, ly);
        spr.setTextColor(tickCol, COL_BG);
        drawText(cardLabels[i / 3], lx, ly, &fonts::Font2);
      }
    }

    // Bearing target blip on outer radar ring
    int bx, by;
    polarToXY(kCx, kCy, 170.0f, flight.bearingDeg - headingOffset, bx, by);
    spr.drawCircle(bx, by, 10, COL_AMBER);
    spr.fillCircle(bx, by, 6, COL_AMBER);
    spr.fillCircle(bx, by, 2, COL_WHITE);

    // Top status pill
    spr.fillRoundRect(94, 34, 172, 26, 13, COL_AMBER);
    spr.setTextDatum(lgfx::middle_center);
    spr.setTextColor(COL_BG, COL_AMBER);
    if (flight.totalInRange > 1) {
      char hdr[24];
      int idx = (flight.displayIndex >= 1) ? flight.displayIndex : 1;
      snprintf(hdr, sizeof(hdr), "OVERHEAD (%d/%d)", idx, flight.totalInRange);
      drawText(hdr, kCx, 47, &fonts::Font2);
    } else {
      drawText("PLANE OVERHEAD", kCx, 47, &fonts::Font2);
    }

    // Callsign + rotated aircraft heading icon
    const char* callsign = flight.callsign[0] ? flight.callsign : "UNKNOWN";
    spr.setFont(&fonts::Font4);
    int csW = spr.textWidth(callsign);
    int planeX = kCx - csW / 2 - 22;
    if (planeX > 48) {
      drawPlaneIcon(planeX, 82, 1.35f, flight.trackDeg - headingOffset, COL_CYAN);
    }
    spr.setTextColor(COL_WHITE, COL_BG);
    drawText(callsign, (planeX > 48) ? (kCx + 12) : kCx, 82, &fonts::Font4);

    // Type & Registration
    char subBuf[40];
    if (flight.aircraftType[0] && flight.registration[0]) {
      snprintf(subBuf, sizeof(subBuf), "%s  -  %s", flight.aircraftType, flight.registration);
    } else if (flight.aircraftType[0]) {
      snprintf(subBuf, sizeof(subBuf), "Type: %s", flight.aircraftType);
    } else if (flight.registration[0]) {
      snprintf(subBuf, sizeof(subBuf), "Reg: %s", flight.registration);
    } else {
      snprintf(subBuf, sizeof(subBuf), "ADS-B Target");
    }
    spr.setTextColor(COL_SKY, COL_BG);
    drawText(subBuf, kCx, 112, &fonts::Font2);

    // 2x2 Cockpit Telemetry HUD Grid (276 x 138)
    spr.fillRoundRect(42, 132, 276, 138, 16, COL_PANEL);
    spr.drawRoundRect(42, 132, 276, 138, 16, COL_PANEL_EDGE);
    spr.drawFastHLine(54, 201, 252, COL_PANEL_EDGE);
    spr.drawFastVLine(kCx, 144, 114, COL_PANEL_EDGE);

    // Top-Left: ALTITUDE + climb/descent indicator
    char altNum[16], altBuf[24];
    if (cfg.useAviationUnits) {
      formatThousands(flight.altitudeFt, altNum, sizeof(altNum));
      snprintf(altBuf, sizeof(altBuf), "%s ft", altNum);
    } else {
      int32_t altM = static_cast<int32_t>(roundf(flight.altitudeFt * 0.3048f));
      formatThousands(altM, altNum, sizeof(altNum));
      snprintf(altBuf, sizeof(altBuf), "%s m", altNum);
    }
    spr.setTextDatum(lgfx::middle_center);
    spr.setTextColor(COL_MUTED, COL_PANEL);
    drawText("ALTITUDE", 111, 150, &fonts::Font0);
    spr.setTextColor(COL_WHITE, COL_PANEL);
    drawText(altBuf, 111, 174, &fonts::Font4);
    if (flight.verticalRateFpm > 250) {
      spr.fillTriangle(164, 168, 159, 177, 169, 177, COL_GREEN);
    } else if (flight.verticalRateFpm < -250) {
      spr.fillTriangle(164, 178, 159, 169, 169, 169, COL_AMBER);
    }

    // Top-Right: GROUND SPEED
    char spdBuf[24];
    if (cfg.useAviationUnits) {
      snprintf(spdBuf, sizeof(spdBuf), "%.0f kt", flight.speedKnots);
    } else {
      snprintf(spdBuf, sizeof(spdBuf), "%.0f km/h", flight.speedKnots * 1.852f);
    }
    spr.setTextColor(COL_MUTED, COL_PANEL);
    drawText("SPEED", 249, 150, &fonts::Font0);
    spr.setTextColor(COL_WHITE, COL_PANEL);
    drawText(spdBuf, 249, 174, &fonts::Font4);

    // Bottom-Left: DISTANCE & BEARING
    char distBuf[28];
    if (cfg.useImperialDist) {
      snprintf(distBuf, sizeof(distBuf), "%.1f mi %s",
               flight.distanceKm * 0.621371f, cardinalDir(flight.bearingDeg));
    } else {
      snprintf(distBuf, sizeof(distBuf), "%.1f km %s",
               flight.distanceKm, cardinalDir(flight.bearingDeg));
    }
    spr.setTextColor(COL_MUTED, COL_PANEL);
    drawText("DISTANCE", 111, 219, &fonts::Font0);
    spr.setTextColor(COL_CYAN, COL_PANEL);
    drawText(distBuf, 111, 244, &fonts::Font4);

    // Bottom-Right: HEADING / TRACK + V/S
    char hdgBuf[24];
    int trk = static_cast<int>(roundf(flight.trackDeg)) % 360;
    if (trk < 0) trk += 360;
    snprintf(hdgBuf, sizeof(hdgBuf), "%03d %s", trk, cardinalDir(flight.trackDeg));
    spr.setTextColor(COL_MUTED, COL_PANEL);
    drawText("HEADING", 249, 219, &fonts::Font0);
    spr.setTextColor(COL_AMBER, COL_PANEL);
    drawText(hdgBuf, 249, 244, &fonts::Font4);

    // Footer: Origin [plane] Destination
    spr.setTextDatum(lgfx::middle_center);
    if (flight.origin[0] && flight.destination[0]) {
      spr.setTextColor(COL_AMBER, COL_BG);
      drawText(flight.origin, kCx - 60, 302, &fonts::Font4);
      drawPlaneIcon(kCx, 302, 1.15f, 90.0f, COL_WHITE);
      drawText(flight.destination, kCx + 60, 302, &fonts::Font4);
    } else {
      spr.setTextColor(COL_MUTED, COL_BG);
      drawText("Route N/A", kCx, 302, &fonts::Font2);
    }
#else
    // Concentric radar rings (240x240)
    spr.drawCircle(kCx, kCy, 115, COL_RADAR_DIM);
    spr.drawCircle(kCx, kCy, 111, COL_RING_DIM);
    spr.drawCircle(kCx, kCy, 80, COL_RADAR_DIM);

    // Cardinal compass ticks & tiny N/E/S/W markers (rotated so compassHeadingDeg points up)
    const char* cardLabels[4] = {"N", "E", "S", "W"};
    spr.setTextDatum(lgfx::middle_center);
    for (int i = 0; i < 4; ++i) {
      float deg = i * 90.0f - headingOffset;
      int x1, y1, x2, y2, lx, ly;
      polarToXY(kCx, kCy, 108.0f, deg, x1, y1);
      polarToXY(kCx, kCy, 116.0f, deg, x2, y2);
      uint16_t tickCol = (i == 0) ? COL_WHITE : COL_TEAL;
      spr.drawLine(x1, y1, x2, y2, tickCol);
      polarToXY(kCx, kCy, 101.0f, deg, lx, ly);
      spr.setTextColor(tickCol, COL_BG);
      drawText(cardLabels[i], lx, ly, &fonts::Font0);
    }

    // Bearing target blip on outer radar ring
    int bx, by;
    polarToXY(kCx, kCy, 113.0f, flight.bearingDeg - headingOffset, bx, by);
    spr.drawCircle(bx, by, 8, COL_AMBER);
    spr.fillCircle(bx, by, 5, COL_AMBER);
    spr.fillCircle(bx, by, 2, COL_WHITE);

    // Top status pill
    spr.fillRoundRect(56, 20, 128, 20, 10, COL_AMBER);
    spr.setTextDatum(lgfx::middle_center);
    spr.setTextColor(COL_BG, COL_AMBER);
    if (flight.totalInRange > 1) {
      char hdr[24];
      int idx = (flight.displayIndex >= 1) ? flight.displayIndex : 1;
      snprintf(hdr, sizeof(hdr), "OVERHEAD (%d/%d)", idx, flight.totalInRange);
      drawText(hdr, kCx, 30, &fonts::Font2);
    } else {
      drawText("PLANE OVERHEAD", kCx, 30, &fonts::Font2);
    }

    // Callsign + rotated aircraft heading icon
    const char* callsign = flight.callsign[0] ? flight.callsign : "UNKNOWN";
    spr.setFont(&fonts::Font4);
    int csW = spr.textWidth(callsign);
    int planeX = kCx - csW / 2 - 14;
    if (planeX > 36) {
      drawPlaneIcon(planeX, 58, 0.9f, flight.trackDeg - headingOffset, COL_CYAN);
    }
    spr.setTextColor(COL_WHITE, COL_BG);
    drawText(callsign, (planeX > 36) ? (kCx + 8) : kCx, 58, &fonts::Font4);

    // Type & Registration
    char subBuf[32];
    if (flight.aircraftType[0] && flight.registration[0]) {
      snprintf(subBuf, sizeof(subBuf), "%s  -  %s", flight.aircraftType, flight.registration);
    } else if (flight.aircraftType[0]) {
      snprintf(subBuf, sizeof(subBuf), "Type: %s", flight.aircraftType);
    } else if (flight.registration[0]) {
      snprintf(subBuf, sizeof(subBuf), "Reg: %s", flight.registration);
    } else {
      snprintf(subBuf, sizeof(subBuf), "ADS-B Target");
    }
    spr.setTextColor(COL_SKY, COL_BG);
    drawText(subBuf, kCx, 82, &fonts::Font2);

    // Telemetry HUD panel
    spr.fillRoundRect(30, 98, 180, 82, 12, COL_PANEL);
    spr.drawRoundRect(30, 98, 180, 82, 12, COL_PANEL_EDGE);
    spr.drawFastHLine(40, 125, 160, COL_PANEL_EDGE);
    spr.drawFastHLine(40, 152, 160, COL_PANEL_EDGE);

    // Altitude row
    char altNum[16], altBuf[24];
    if (cfg.useAviationUnits) {
      formatThousands(flight.altitudeFt, altNum, sizeof(altNum));
      snprintf(altBuf, sizeof(altBuf), "%s ft", altNum);
    } else {
      int32_t altM = static_cast<int32_t>(roundf(flight.altitudeFt * 0.3048f));
      formatThousands(altM, altNum, sizeof(altNum));
      snprintf(altBuf, sizeof(altBuf), "%s m", altNum);
    }
    spr.setTextDatum(lgfx::middle_left);
    spr.setTextColor(COL_MUTED, COL_PANEL);
    drawText("ALT", 42, 112, &fonts::Font2);
    spr.setTextDatum(lgfx::middle_right);
    spr.setTextColor(COL_WHITE, COL_PANEL);
    drawText(altBuf, 198, 112, &fonts::Font2);

    // Vertical trend arrow
    if (flight.verticalRateFpm > 250) {
      spr.fillTriangle(116, 107, 111, 116, 121, 116, COL_GREEN);
    } else if (flight.verticalRateFpm < -250) {
      spr.fillTriangle(116, 117, 111, 108, 121, 108, COL_AMBER);
    }

    // Speed row
    char spdBuf[24];
    if (cfg.useAviationUnits) {
      snprintf(spdBuf, sizeof(spdBuf), "%.0f kt", flight.speedKnots);
    } else {
      snprintf(spdBuf, sizeof(spdBuf), "%.0f km/h", flight.speedKnots * 1.852f);
    }
    spr.setTextDatum(lgfx::middle_left);
    spr.setTextColor(COL_MUTED, COL_PANEL);
    drawText("SPD", 42, 139, &fonts::Font2);
    spr.setTextDatum(lgfx::middle_right);
    spr.setTextColor(COL_WHITE, COL_PANEL);
    drawText(spdBuf, 198, 139, &fonts::Font2);

    // Distance & Bearing row
    char distBuf[28];
    if (cfg.useImperialDist) {
      snprintf(distBuf, sizeof(distBuf), "%.1f mi %s",
               flight.distanceKm * 0.621371f, cardinalDir(flight.bearingDeg));
    } else {
      snprintf(distBuf, sizeof(distBuf), "%.1f km %s",
               flight.distanceKm, cardinalDir(flight.bearingDeg));
    }
    spr.setTextDatum(lgfx::middle_left);
    spr.setTextColor(COL_MUTED, COL_PANEL);
    drawText("DIST", 42, 166, &fonts::Font2);
    spr.setTextDatum(lgfx::middle_right);
    spr.setTextColor(COL_CYAN, COL_PANEL);
    drawText(distBuf, 198, 166, &fonts::Font2);

    // Footer: Origin [plane] Destination
    spr.setTextDatum(lgfx::middle_center);
    if (flight.origin[0] && flight.destination[0]) {
      bool shortCodes = (strlen(flight.origin) <= 3 && strlen(flight.destination) <= 3);
      const lgfx::IFont* routeFont = shortCodes ? &fonts::Font4 : &fonts::Font2;
      int offset = shortCodes ? 36 : 42;
      spr.setTextColor(COL_AMBER, COL_BG);
      drawText(flight.origin, kCx - offset, 200, routeFont);
      drawPlaneIcon(kCx, 200, 0.85f, 90.0f, COL_WHITE);
      drawText(flight.destination, kCx + offset, 200, routeFont);
    } else {
      spr.setTextColor(COL_MUTED, COL_BG);
      drawText("Route N/A", kCx, 200, &fonts::Font2);
    }
#endif
  });
}

} // namespace Display
