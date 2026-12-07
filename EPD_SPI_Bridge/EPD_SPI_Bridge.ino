// EPD_SPI_Bridge —— 纯透传桥
// 板子只做四件事：拉 CS/DC/RST、发字节、轮询 BUSY、回报耗时。
// 不认识 UC8179 的任何寄存器、LUT、波形；所有驱动逻辑都在 PC 端 Python 里。
//
// 帧格式（PC -> 板）
//   A5 5A | op | len_lo len_hi | payload[len] | crc8(op,len,payload)
// 应答（板 -> PC）
//   5B | op | status | us[4 LE] | n | payload[n] | crc8(payload)
//   status: 0=ok 1=busy 超时 2=crc 错 3=参数错 4=长度超限
//
// op 表
//   01 PING                     -> ok
//   02 SETPIN [pin, lvl]        pin: 0=CS 1=DC 2=RST
//   03 RSTP   [ms]              复位脉冲（低 ms 毫秒再拉高）
//   04 W      [cmd, data...]    DC=0 发 cmd，再 DC=1 发其余（整块一次 CS）
//   05 DATA   [raw...]          DC=1 整块写
//   06 BUSY   [lvl, ms_lo, ms_hi]  等到 BUSY==lvl，0=无限（内部封顶 60 s）
//   07 SPI    [mhz]             切 SPI 时钟
//   08 INFO                     -> 文本
//   09 SCRIPT [dc, len_lo, len_hi, bytes]...  一串短写，一次往返
//   0A HB                       心跳（喂看门狗）

#include <SPI.h>

static const int PIN_CS = 10, PIN_DC = 9, PIN_RST = 8, PIN_BUSY = 18;
static const int PIN_SCK = 12, PIN_MOSI = 11;

static uint8_t* buf = nullptr;
static size_t   bufCap = 0;
static uint32_t spiHz = 10000000;
static uint32_t lastRx = 0;
static bool     safeState = false;

// ---------------------------------------------------------------- 工具
static uint8_t crc8(const uint8_t* p, size_t n)
{
  uint8_t c = 0;
  while (n--) {
    c ^= *p++;
    for (int i = 0; i < 8; i++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
  }
  return c;
}

static void reply(uint8_t op, uint8_t st, uint32_t us, const uint8_t* extra = nullptr, uint8_t n = 0)
{
  uint8_t h[8];
  h[0] = 0x5B; h[1] = op; h[2] = st;
  h[3] = (uint8_t)us; h[4] = (uint8_t)(us >> 8); h[5] = (uint8_t)(us >> 16); h[6] = (uint8_t)(us >> 24);
  h[7] = n;
  Serial.write(h, 8);
  if (n && extra) {
    Serial.write(extra, n);
    uint8_t c = crc8(extra, n);
    Serial.write(&c, 1);
  }
  Serial.flush();
}

static bool waitBusy(uint8_t level, uint32_t toMs)
{
  uint32_t cap = toMs ? toMs : 60000UL;
  uint32_t t0 = micros();
  while (digitalRead(PIN_BUSY) != level) {
    if ((micros() - t0) / 1000UL > cap) return false;
    delayMicroseconds(20);
  }
  return true;
}

// 通信断了就把屏安全断电，避免卡在半刷新
static void safeOff()
{
  if (safeState) return;
  safeState = true;
  digitalWrite(PIN_CS, 0); digitalWrite(PIN_DC, 0);
  SPI.transfer(0x02);
  digitalWrite(PIN_CS, 1);
  delay(5);
  digitalWrite(PIN_RST, 0); delay(5); digitalWrite(PIN_RST, 1);
}

// ---------------------------------------------------------------- 初始化
void setup()
{
  Serial.setRxBufferSize(16384);
  Serial.begin(2000000);

  pinMode(PIN_CS, OUTPUT);  digitalWrite(PIN_CS, 1);
  pinMode(PIN_DC, OUTPUT);  digitalWrite(PIN_DC, 1);
  pinMode(PIN_RST, OUTPUT); digitalWrite(PIN_RST, 1);
  pinMode(PIN_BUSY, INPUT);

  SPI.begin(PIN_SCK, -1, PIN_MOSI, -1);
  SPI.beginTransaction(SPISettings(spiHz, MSBFIRST, SPI_MODE0));

  bufCap = 128 * 1024;
#ifdef BOARD_HAS_PSRAM
  buf = (uint8_t*)ps_malloc(bufCap);
#endif
  if (!buf) buf = (uint8_t*)malloc(bufCap);
  if (!buf) {
    bufCap = 48 * 1024;
    buf = (uint8_t*)malloc(bufCap);
  }
  lastRx = millis();
}

// ---------------------------------------------------------------- 收帧
static bool readExact(uint8_t* p, size_t n)
{
  size_t got = 0;
  uint32_t t0 = millis();
  while (got < n) {
    int r = Serial.readBytes(p + got, n - got);
    got += r;
    if (millis() - t0 > 3000) return false;
  }
  return true;
}

static void loopOnce()
{
  // 找帧头 A5 5A
  int b = Serial.read();
  if (b < 0) return;
  if (b != 0xA5) return;
  int c = Serial.read();
  if (c < 0) { delayMicroseconds(200); c = Serial.read(); if (c < 0) return; }
  if (c != 0x5A) return;
  lastRx = millis();
  safeState = false;

  uint8_t hd[3];
  if (!readExact(hd, 3)) return;
  uint8_t  op  = hd[0];
  uint16_t len = (uint16_t)hd[1] | ((uint16_t)hd[2] << 8);
  if (len > bufCap) { reply(op, 4, 0); return; }
  if (len && !readExact(buf, len)) return;
  uint8_t crc = 0;
  if (!readExact(&crc, 1)) return;

  uint8_t tmp[3] = {op, hd[1], hd[2]};
  uint8_t c1 = crc8(tmp, 3);
  uint8_t crcAll = c1;
  for (uint16_t i = 0; i < len; i++) {
    crcAll ^= buf[i];
    for (int k = 0; k < 8; k++) crcAll = (crcAll & 0x80) ? (uint8_t)((crcAll << 1) ^ 0x07) : (uint8_t)(crcAll << 1);
  }
  if (crcAll != crc) { reply(op, 2, 0); return; }

  uint32_t t0 = micros();
  switch (op) {
    case 0x01:
      reply(op, 0, 0);
      break;

    case 0x02: {                       // SETPIN [pin, lvl]
      if (len < 2) { reply(op, 3, 0); break; }
      int pin = buf[0] == 0 ? PIN_CS : (buf[0] == 1 ? PIN_DC : PIN_RST);
      digitalWrite(pin, buf[1] ? 1 : 0);
      reply(op, 0, micros() - t0);
      break;
    }

    case 0x03: {                       // RSTP [ms]
      uint16_t ms = len >= 2 ? ((uint16_t)buf[0] | ((uint16_t)buf[1] << 8)) : 10;
      digitalWrite(PIN_RST, 0); delay(ms);
      digitalWrite(PIN_RST, 1); delay(ms);
      reply(op, 0, micros() - t0);
      break;
    }

    case 0x04: {                       // W [cmd, data...]
      if (len < 1) { reply(op, 3, 0); break; }
      digitalWrite(PIN_CS, 0); digitalWrite(PIN_DC, 0);
      SPI.transfer(buf[0]);
      if (len > 1) {
        digitalWrite(PIN_DC, 1);
        SPI.writeBytes(buf + 1, len - 1);
      }
      digitalWrite(PIN_CS, 1);
      reply(op, 0, micros() - t0);
      break;
    }

    case 0x05: {                       // DATA [mode, raw]  mode:0=整体 1=开始 2=续 3=结束
      if (len < 1) { reply(op, 3, 0); break; }
      uint8_t mode = buf[0];
      if (mode == 0 || mode == 1) { digitalWrite(PIN_CS, 0); digitalWrite(PIN_DC, 1); }
      if (len > 1) SPI.writeBytes(buf + 1, len - 1);
      if (mode == 0 || mode == 3) digitalWrite(PIN_CS, 1);
      reply(op, 0, micros() - t0);
      break;
    }

    case 0x06: {                       // BUSY [lvl, ms]
      if (len < 1) { reply(op, 3, 0); break; }
      uint32_t to = len >= 3 ? ((uint32_t)buf[1] | ((uint32_t)buf[2] << 8)) : 0;
      bool ok = waitBusy(buf[0], to);
      reply(op, ok ? 0 : 1, micros() - t0);
      break;
    }

    case 0x07: {                       // SPI [mhz]
      if (len < 1) { reply(op, 3, 0); break; }
      uint32_t mhz = buf[0];
      if (mhz < 1) mhz = 1;
      if (mhz > 40) mhz = 40;
      if (mhz * 1000000UL != spiHz) {
        SPI.endTransaction();
        spiHz = mhz * 1000000UL;
        SPI.beginTransaction(SPISettings(spiHz, MSBFIRST, SPI_MODE0));
      }
      reply(op, 0, micros() - t0);
      break;
    }

    case 0x08: {                       // INFO
      static uint8_t txt[48];
      int n = snprintf((char*)txt, sizeof(txt), "EPD_SPI_Bridge 800x480 spi=%luMHz", (unsigned long)(spiHz / 1000000));
      reply(op, 0, 0, txt, (uint8_t)n);
      break;
    }

    case 0x09: {                       // SCRIPT
      uint16_t i = 0;
      while (i + 3 <= len) {
        uint8_t dc = buf[i];
        uint16_t l = (uint16_t)buf[i + 1] | ((uint16_t)buf[i + 2] << 8);
        i += 3;
        if (i + l > len) break;
        digitalWrite(PIN_CS, 0); digitalWrite(PIN_DC, dc ? 1 : 0);
        if (l) SPI.writeBytes(buf + i, l);
        digitalWrite(PIN_CS, 1);
        i += l;
      }
      reply(op, 0, micros() - t0);
      break;
    }

    case 0x0A:                         // HB
      reply(op, 0, 0);
      break;

    default:
      reply(op, 3, 0);
      break;
  }
}

void loop()
{
  loopOnce();
  if (millis() - lastRx > 10000) safeOff();
}
