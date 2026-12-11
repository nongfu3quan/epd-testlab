// Panel plumbing: same direct 800x480 driver and the same refresh recipe the PC
// carousel used — K1/W2 white wipe, then K1/W1 page draw (b/w fast), plus one
// tri-colour full flush (OTP waveform, ~25 s) at round boundaries.
#pragma once
#include <SPI.h>
#include <GxEPD2_750c_GDEW075Z08.h>

static const int PIN_CS = 10, PIN_DC = 9, PIN_RST = 8, PIN_BUSY = 18;
static const int PIN_SCK = 12, PIN_MOSI = 11, PIN_MISO = 13;

static GxEPD2_750c_GDEW075Z08 epd(PIN_CS, PIN_DC, PIN_RST, PIN_BUSY);

void panelBegin()
{
  SPI.end();
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, -1);
  epd.init(0, true, 10, false);     // 10 ms reset pulse: 2 ms was below what UC8179 wants
  epd.setBwFrames(1);
  epd.setBwFramesWhite(1);
}

static void bwRefresh(bool whiteWipe)
{
  epd.setBwFrames(1);
  epd.setBwFramesWhite(whiteWipe ? 2 : 1);
  epd.writeImageToCurrent(planeBW, 0, 0, SCR_W, SCR_H, false);
  epd.refresh_bw(0, 0, SCR_W, SCR_H);
  // keep the controller's "previous" plane in sync; writing current a second time
  // here just pushed another 48 KB over SPI for nothing
  epd.writeImageToPrevious(planeBW, 0, 0, SCR_W, SCR_H, false);
}

// Full tri-colour refresh: wipes ghosting, ~25 s, and seeds the previous plane.
void panelShowColor()
{
  epd.setBwFrames(1);
  epd.setBwFramesWhite(1);
  epd.writeImage(planeBW, planeRD, 0, 0, SCR_W, SCR_H, false);
  epd.refresh(false);
  epd.writeImageToPrevious(planeBW, 0, 0, SCR_W, SCR_H, false);
  epd.powerOff();
}

// Erase the glass to paper white with the strong white phase (K1/W2).
void panelWipeWhite()
{
  canvasClear(CW);
  bwRefresh(true);
}

// (温度探针 panelTempC 已删：这块 FPC 没有 SDO，SPI 读不出温度，退化成 MCU 结温 + 固定偏移，
//  而且全工程没有任何一处调用它——留着只是一段每次编译都要过的死代码。)


// Draw the freshly rendered page (K1/W1).
void panelShowBW()
{
  bwRefresh(false);
}

// Only the clock box, ~1.5-2 s.
void panelShowClock(int x, int y, int w, int h)
{
  static uint8_t sub[128 * 64];              // 128 x 64 = one clock box, 8 KB
  size_t stride = (size_t)(w / 8);
  if (stride * (size_t)h > sizeof(sub)) return;
  for (int r = 0; r < h; r++)
    memcpy(sub + r * stride, planeBW + (size_t)(y + r) * ROW_B + x / 8, stride);
  epd.writeImagePartToCurrent(sub, 0, 0, w, h, x, y, w, h, false);
  epd.refresh_bw(x, y, w, h);
  epd.writeImagePartToPrevious(sub, 0, 0, w, h, x, y, w, h, false);
}
