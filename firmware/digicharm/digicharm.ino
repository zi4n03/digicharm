// digicharm firmware
// board: waveshare esp32-s3-touch-amoled-1.43
// libs: LovyanGFX 1.2.33, NimBLE-Arduino 2.5.2
// arduino: ESP32S3 Dev Module, 16MB flash, OPI PSRAM, USB CDC on boot,
//          partition "16M Flash (3MB APP/9.9MB FATFS)"
//
// features: clock (pcf85063), iphone time + notifications (cts / ancs),
//           sudoku, photos + clips over the charm's own wifi
//
// pairing: nrf connect app -> connect -> pair -> allow notifications
// forget iphone: hold left while tapping rst
//
// controls (right = next page, left = back, mid = select, hold mid = clock)
//   clock      mid: notes
//   notes      mid: open, swipe: scroll
//   note       left: clear, right: next
//   sudoku     tap a box, tap a cell, pick from the ring (x clears)
//   photos     mid: view, swipe: next, "add photos": upload mode
//   anywhere   hold left + right 3 s: restart
//
// files: digicharm_fonts.h, digicharm_characters.h,
//        digicharm_sudoku_puzzles.h, digicharm_upload_page.h

#include <LovyanGFX.hpp>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <time.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <FFat.h>
#include "digicharm_fonts.h"
#include "digicharm_characters.h"
#include "digicharm_sudoku_puzzles.h"
#include "digicharm_upload_page.h"

// ---- settings ----
#define CHARM THEME_KITTY
#define CHARM_NAME ""         // bluetooth + wifi name, "" = shell name
#define SCREEN_ROTATION 2     // 1 or 3 in the case
#define BRIGHTNESS 160        // 0-255
#define SLEEP_AFTER_MS 10000  // screen off after idle
#define NOTE_SLEEP_MS 15000   // idle timeout on an open note
#define GAME_SLEEP_MS 30000   // idle timeout in games
#define BUILD_DELAY_S 30      // compile-to-boot delay for the build-time clock
#define PANEL_X_OFFSET 6      // try 0 if the image is shifted
#define MAX_NOTES 10
#define BOOT_TEST 0           // 1 = rgb startup test

// ---- pins ----
#define PIN_QSPI_CS 9
#define PIN_QSPI_CLK 10
#define PIN_QSPI_D0 11
#define PIN_QSPI_D1 12
#define PIN_QSPI_D2 13
#define PIN_QSPI_D3 14
#define PIN_LCD_RST 21
#define PIN_LCD_EN 42
#define PIN_TP_SDA 47
#define PIN_TP_SCL 48

#define PIN_BOOT 0
#define PIN_LEFT 1
#define PIN_MID 2
#define PIN_RIGHT 3

#define RTC_ADDR 0x51  // pcf85063

static const int W = 466, H = 466, CX = 233;

// ---- display ----
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_CO5300 _panel;
  lgfx::Bus_SPI _bus;
  lgfx::Touch_FT5x06 _touch;
public:
  LGFX() {
    {
      auto cfg = _bus.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read = 16000000;
      cfg.spi_3wire = true;
      cfg.use_lock = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = PIN_QSPI_CLK;
      cfg.pin_io0 = PIN_QSPI_D0;
      cfg.pin_io1 = PIN_QSPI_D1;
      cfg.pin_io2 = PIN_QSPI_D2;
      cfg.pin_io3 = PIN_QSPI_D3;
      cfg.pin_dc = -1;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {
      auto cfg = _panel.config();
      cfg.pin_cs = PIN_QSPI_CS;
      cfg.pin_rst = PIN_LCD_RST;
      cfg.pin_busy = -1;
      cfg.panel_width = W;
      cfg.panel_height = H;
      cfg.memory_width = W;
      cfg.memory_height = H;
      cfg.offset_x = PANEL_X_OFFSET;
      cfg.offset_y = 0;
      cfg.offset_rotation = 0;
      cfg.readable = false;
      cfg.invert = false;
      cfg.rgb_order = false;
      cfg.dlen_16bit = false;
      cfg.bus_shared = false;
      _panel.config(cfg);
    }
    {
      auto cfg = _touch.config();
      cfg.x_min = 0;
      cfg.x_max = W - 1;
      cfg.y_min = 0;
      cfg.y_max = H - 1;
      cfg.pin_int = -1;
      cfg.bus_shared = false;
      cfg.offset_rotation = 0;
      cfg.i2c_port = 0;
      cfg.i2c_addr = 0x38;
      cfg.pin_sda = PIN_TP_SDA;
      cfg.pin_scl = PIN_TP_SCL;
      cfg.freq = 400000;
      _touch.config(cfg);
      _panel.setTouch(&_touch);
    }
    setPanel(&_panel);
  }
};

LGFX lcd;
LGFX_Sprite canvas(&lcd);

// ---- theme colors ----
struct ThemeColors {
  uint32_t accent, accentInk, soft, ink, shadow, alt, altInk, muted, body, card, cardHi, cardLine, b1, b2, b3, bubbleInk;
};
const ThemeColors THEME_COLORS[] = {
  // bunny: white + red
  { 0xE8202E, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xE8202E, 0xFFFFFF, 0x2A0A0D, 0xBDBDBD, 0xE6E6E6, 0x1A0B0D, 0x2A1013, 0x3A1519, 0xFFE1E3, 0xFF7A84, 0xE8202E, 0x2A0A0D },
  // kitty: white + red
  { 0xE8202E, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xE8202E, 0xFFFFFF, 0x2A0A0D, 0xBDBDBD, 0xE6E6E6, 0x1A0B0D, 0x2A1013, 0x3A1519, 0xFFE1E3, 0xFF7A84, 0xE8202E, 0x2A0A0D },
  // star: baby blue + baby pink
  { 0x9FD3FF, 0x13263A, 0xFFB8D2, 0xFFFFFF, 0xFFB8D2, 0xFFB8D2, 0x3A1D2A, 0xB9C3CF, 0xE6EEF6, 0x0C141D, 0x142232, 0x22364A, 0xEEF8FF, 0xC6E6FF, 0x9FD3FF, 0x13263A },
  // cloud: yellow + brown
  { 0xFFD23F, 0x3B2414, 0xFFE58A, 0xFFF8E1, 0x8A5A2B, 0xA0702A, 0xFFF8E1, 0xCFC3A8, 0xF2EAD6, 0x18120A, 0x261C0E, 0x3A2C14, 0xFFF8D6, 0xFFE58A, 0xFFD23F, 0x3B2414 },
  // crown: purple + black
  { 0x8E44D6, 0xFFFFFF, 0xC9A6FF, 0xFFFFFF, 0x8E44D6, 0xC9A6FF, 0x1A0B2B, 0xB8ADC7, 0xE9E2F2, 0x120A1C, 0x1E1030, 0x2C1846, 0xF1E8FF, 0xC9A6FF, 0x8E44D6, 0x1A0B2B },
};
const ThemeColors &TC = THEME_COLORS[CHARM];
const uint32_t USER_COLORS[] = { 0xFF4D57, 0xFF4D57, 0xFFB8D2, 0xFFD23F, 0xC9A6FF };  // sudoku entries
const uint32_t TC_USER = USER_COLORS[CHARM];
const uint32_t DOT_GREY = 0x737373;
const uint32_t PILL_TEXT = 0x1F1A22;
const uint32_t PILL_EDGE = 0x8F8A99;

// pixel apples
const char *APPLE_BIG[] = {
  "....S....",
  "....SLL..",
  ".RRRSRRR.",
  "RRWRRRRRR",
  "RWRRRRRRR",
  "RRRRRRRRR",
  "RRRRRRRRR",
  ".RRRRRRR.",
  "..RR.RR..",
};
const char *APPLE_SMALL[] = {
  "...S...",
  "...SL..",
  ".RRSRR.",
  "RWRRRRR",
  "RRRRRRR",
  "RRRRRRR",
  ".RR.RR.",
};

// ---- types (above functions for arduino's auto prototypes) ----
struct Btn {
  int pin;
  bool down;
  uint32_t changedAt, downAt;
  bool longDone, consumed;
};
enum BtnId { B_BOOT, B_LEFT, B_MID, B_RIGHT };
Btn btns[] = { { PIN_BOOT, false, 0, 0, false, false }, { PIN_LEFT, false, 0, 0, false, false }, { PIN_MID, false, 0, 0, false, false }, { PIN_RIGHT, false, 0, 0, false, false } };

struct Clock {
  int year, month, day, weekday, hour, minute, second;
};

struct Note {
  uint32_t uid;
  uint8_t category, flags;
  char app[24];
  char title[64];
  char msg[160];
  uint32_t at;  // millis() when it arrived
};

struct AncsEvent {
  uint8_t eventId, flags, category;
  uint32_t uid;
};

struct AppName {
  const char *id, *name;
};

enum Screen { SCR_CLOCK, SCR_NOTES, SCR_NOTE, SCR_SUDOKU, SCR_SDK_BOARD, SCR_SDK_BOX, SCR_SDK_WIN, SCR_PHOTOS, SCR_GALLERY, SCR_UPLOAD };
void drawSudokuPage();
void drawSudokuBoard();
void drawSudokuBox();
void drawSudokuWin();
void drawPhotosPage();
void drawGallery();
void drawUploadScreen();
void uploadStart();
void uploadStop();

// ---- state ----
// survives reset, not power loss: last boot stage
RTC_NOINIT_ATTR uint32_t bootMagic;
RTC_NOINIT_ATTR uint32_t bootStage;
const char *STAGE_NAMES[] = { "?", "screen start", "memory", "clock chip", "bluetooth", "running fine" };

Clock nowTime;
bool clockOk = false, clockLost = false;
int shownMinute = -1;

Screen screen = SCR_CLOCK;
bool awake = true, needRedraw = true;
char charmName[33];  // see CHARM_NAME
uint32_t lastInput = 0, lastClockRead = 0;

Note notes[MAX_NOTES];

// sudoku, saved to flash
uint8_t sdkVal[81];
bool sdkGiven[81];
bool sdkActive = false;
uint32_t sdkMs = 0, sdkWinMs = 0, lastGameTick = 0;
int sdkBox = 4, sdkCell = 4;
int noteCount = 0, listSel = 0, noteSel = 0, unread = 0;

bool touching = false, touchConsumed = false;
int tsx = 0, tsy = 0, tlx = 0, tly = 0;

// ble: flags set from the ble task
static const char *ANCS_SERVICE = "7905F431-B5CE-4E99-A40F-4B1E122D00D0";
static const char *ANCS_NOTIF_SRC = "9FBF120D-6301-42D9-8C58-25E699A21DBD";
static const char *ANCS_CONTROL = "69D1D8F3-45E1-49A8-9821-9BBDFDAAD9D9";
static const char *ANCS_DATA_SRC = "22EAC6E9-24D6-4BB5-BE44-B36ACE7C7BFB";

NimBLEServer *bleServer = nullptr;
NimBLERemoteCharacteristic *ancsControl = nullptr;
volatile bool bleConnected = false, bleSecure = false, bleSetupNeeded = false;
volatile uint16_t bleHandle = 0xFFFF;
bool phoneReady = false, wasConnected = false, bonded = false;
uint32_t connectedAt = 0, nextSetupTry = 0;

QueueHandle_t ancsQueue;
portMUX_TYPE dsMux = portMUX_INITIALIZER_UNLOCKED;
uint8_t dsBuf[640];
volatile size_t dsLen = 0;
portMUX_TYPE ctsMux = portMUX_INITIALIZER_UNLOCKED;
uint8_t ctsBuf[10];
volatile bool ctsPending = false;

bool fetching = false;
uint32_t fetchUid = 0, fetchStart = 0;
uint8_t fetchEvent = 0, fetchFlags = 0, fetchCat = 0;

const AppName APP_NAMES[] = {
  { "com.apple.MobileSMS", "messages" },
  { "com.apple.mobilephone", "phone" },
  { "com.apple.mobilecal", "calendar" },
  { "com.apple.mobilemail", "mail" },
  { "com.apple.reminders", "reminders" },
  { "com.apple.facetime", "facetime" },
  { "com.apple.findmy", "find my" },
  { "com.apple.Health", "health" },
  { "com.burbn.instagram", "instagram" },
  { "com.zhiliaoapp.musically", "tiktok" },
  { "net.whatsapp.WhatsApp", "whatsapp" },
  { "com.hammerandchisel.discord", "discord" },
  { "com.toyopagroup.picaboo", "snapchat" },
  { "com.atebits.Tweetie2", "x" },
  { "com.google.Gmail", "gmail" },
  { "com.tinyspeck.chatlyio", "slack" },
  { "com.spotify.client", "spotify" },
  { "com.google.ios.youtube", "youtube" },
  { "pinterest", "pinterest" },
};

// ---- rtc (pcf85063) ----
static uint8_t bcd2bin(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
static uint8_t bin2bcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }

bool rtcRead(Clock &c, bool &lost) {
  uint8_t reg = 0x04, b[7];
  // via lgfx i2c, shared with touch
  if (!lgfx::i2c::transactionWriteRead(0, RTC_ADDR, &reg, 1, b, 7, 400000).has_value()) return false;
  lost = b[0] & 0x80;  // OS bit: clock was reset
  c.second = bcd2bin(b[0] & 0x7F);
  c.minute = bcd2bin(b[1] & 0x7F);
  c.hour = bcd2bin(b[2] & 0x3F);
  c.day = bcd2bin(b[3] & 0x3F);
  c.weekday = b[4] & 0x07;
  c.month = bcd2bin(b[5] & 0x1F);
  c.year = 2000 + bcd2bin(b[6]);
  return true;
}

bool rtcWrite(const Clock &c) {
  uint8_t b[8] = {
    0x04,
    bin2bcd(c.second),  // also clears OS bit
    bin2bcd(c.minute),
    bin2bcd(c.hour),
    bin2bcd(c.day),
    (uint8_t)c.weekday,
    bin2bcd(c.month),
    bin2bcd(c.year % 100),
  };
  return lgfx::i2c::transactionWrite(0, RTC_ADDR, b, 8, 400000).has_value();
}

int weekdayOf(int year, int month, int day) {
  struct tm t = {};
  t.tm_year = year - 1900;
  t.tm_mon = month - 1;
  t.tm_mday = day;
  t.tm_hour = 12;
  mktime(&t);
  return t.tm_wday;  // 0 = sunday
}

// __DATE__ looks like "Nov 19 2026", __TIME__ like "14:03:22"
Clock buildTime() {
  const char *months = "JanFebMarAprMayJunJulAugSepOctNovDec";
  char m[4] = { __DATE__[0], __DATE__[1], __DATE__[2], 0 };
  struct tm t = {};
  t.tm_mon = (strstr(months, m) - months) / 3;
  t.tm_mday = atoi(__DATE__ + 4);
  t.tm_year = atoi(__DATE__ + 7) - 1900;
  t.tm_hour = atoi(__TIME__);
  t.tm_min = atoi(__TIME__ + 3);
  t.tm_sec = atoi(__TIME__ + 6);
  time_t s = mktime(&t) + BUILD_DELAY_S;
  struct tm o;
  localtime_r(&s, &o);
  return { o.tm_year + 1900, o.tm_mon + 1, o.tm_mday, o.tm_wday, o.tm_hour, o.tm_min, o.tm_sec };
}

// set from build time once per upload, until the iphone sets it
void setClockFromBuildOnce() {
  Preferences prefs;
  prefs.begin("digicharm", false);
  String built = String(__DATE__) + " " + __TIME__;
  if (prefs.getString("built", "") != built) {
    Clock c = buildTime();
    if (rtcWrite(c)) prefs.putString("built", built);
  }
  prefs.end();
}

// cts: year (2), month, day, h, m, s, ...
void applyPhoneTime(const uint8_t *d, size_t n) {
  if (n < 7) return;
  Clock c;
  c.year = d[0] | (d[1] << 8);
  c.month = d[2];
  c.day = d[3];
  c.hour = d[4];
  c.minute = d[5];
  c.second = d[6];
  if (c.year < 2020 || c.month < 1 || c.month > 12 || c.day < 1 || c.day > 31) return;
  c.weekday = weekdayOf(c.year, c.month, c.day);
  if (rtcWrite(c)) {
    nowTime = c;
    clockOk = true;
    clockLost = false;
    shownMinute = -1;
    needRedraw = true;
  }
}

// a reset mid-transfer can leave sda held low.
// 9+ clocks release it.
void freeStuckI2C() {
  pinMode(PIN_TP_SDA, INPUT_PULLUP);
  pinMode(PIN_TP_SCL, OUTPUT_OPEN_DRAIN);
  digitalWrite(PIN_TP_SCL, HIGH);
  delayMicroseconds(10);
  for (int i = 0; i < 18 && digitalRead(PIN_TP_SDA) == LOW; i++) {
    digitalWrite(PIN_TP_SCL, LOW);
    delayMicroseconds(10);
    digitalWrite(PIN_TP_SCL, HIGH);
    delayMicroseconds(10);
  }
  pinMode(PIN_TP_SDA, OUTPUT_OPEN_DRAIN);  // stop condition
  digitalWrite(PIN_TP_SDA, LOW);
  delayMicroseconds(10);
  digitalWrite(PIN_TP_SCL, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TP_SDA, HIGH);
  delayMicroseconds(10);
  pinMode(PIN_TP_SDA, INPUT);
  pinMode(PIN_TP_SCL, INPUT);
}

// ---- text ----
// map common utf-8 (quotes, accents) to ascii, drop the rest
void cleanText(const uint8_t *s, size_t n, char *out, size_t cap) {
  static const char LATIN[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
  size_t o = 0;
  auto put = [&](const char *t) {
    while (*t && o + 1 < cap) {
      char ch = *t++;
      if (ch == ' ' && (o == 0 || out[o - 1] == ' ')) continue;
      out[o++] = ch;
    }
  };
  size_t i = 0;
  while (i < n && o + 1 < cap) {
    uint8_t c = s[i];
    if (c < 0x80) {
      char t[2] = { (char)((c < 32) ? ' ' : c), 0 };
      put(t);
      i++;
      continue;
    }
    int len = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1;
    if (i + len > n) break;
    uint32_t cp = 0;
    if (len == 2) cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F);
    else if (len == 3) cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
    i += len;
    if (cp >= 0xC0 && cp <= 0xFF) {
      char t[2] = { LATIN[cp - 0xC0], 0 };
      put(t);
    } else if (cp == 0x2018 || cp == 0x2019 || cp == 0x02BC) put("'");
    else if (cp == 0x201C || cp == 0x201D) put("\"");
    else if (cp == 0x2026) put("...");
    else if (cp == 0x2013 || cp == 0x2014) put("-");
    else if (cp == 0x00A0) put(" ");
    else if (cp == 0x2022) put("*");
    // emoji etc: skip
  }
  while (o > 0 && out[o - 1] == ' ') o--;
  out[o] = 0;
}

void appNameFor(const char *bundle, char *out, size_t cap) {
  for (auto &a : APP_NAMES)
    if (strstr(bundle, a.id)) {
      snprintf(out, cap, "%s", a.name);
      return;
    }
  const char *last = strrchr(bundle, '.');
  snprintf(out, cap, "%s", last ? last + 1 : bundle);
  for (char *p = out; *p; p++) *p = tolower(*p);
}

// truncate with "..." to fit maxW
void fitText(char *s, int maxW) {
  if (canvas.textWidth(s) <= maxW) return;
  size_t n = strlen(s);
  while (n > 0) {
    s[--n] = 0;
    char tmp[200];
    snprintf(tmp, sizeof(tmp), "%s...", s);
    if (canvas.textWidth(tmp) <= maxW) {
      strcpy(s, tmp);
      return;
    }
  }
}

// word wrap, maxLines lines, maxW px
int wrapText(const char *text, int maxW, char lines[][64], int maxLines) {
  int count = 0;
  const char *p = text;
  while (*p && count < maxLines) {
    while (*p == ' ') p++;
    if (!*p) break;
    char line[64] = "";
    size_t used = 0;
    const char *lineStart = p;
    while (*p) {
      const char *wordEnd = p;
      while (*wordEnd && *wordEnd != ' ') wordEnd++;
      size_t wlen = wordEnd - p;
      char trial[64];
      size_t tlen = used ? snprintf(trial, sizeof(trial), "%s %.*s", line, (int)wlen, p) : snprintf(trial, sizeof(trial), "%.*s", (int)wlen, p);
      if (tlen < sizeof(trial) && canvas.textWidth(trial) <= maxW) {
        strcpy(line, trial);
        used = strlen(line);
        p = wordEnd;
        while (*p == ' ') p++;
        continue;
      }
      if (used == 0) {  // single long word: break by char
        size_t k = 0;
        while (p[k] && p[k] != ' ' && k < 62) {
          line[k] = p[k];
          line[k + 1] = 0;
          if (canvas.textWidth(line) > maxW) {
            line[k] = 0;
            break;
          }
          k++;
        }
        if (k == 0) k = 1;
        p += k;
      }
      break;
    }
    if (p == lineStart) p++;  // always advance
    strcpy(lines[count++], line);
  }
  while (*p == ' ') p++;
  if (*p && count > 0) {  // overflow: end with "..."
    char *last = lines[count - 1];
    char tmp[70];
    snprintf(tmp, sizeof(tmp), "%s...", last);
    while (canvas.textWidth(tmp) > maxW && strlen(last) > 0) {
      last[strlen(last) - 1] = 0;
      snprintf(tmp, sizeof(tmp), "%s...", last);
    }
    snprintf(last, 64, "%s", tmp);
  }
  return count;
}

void timeAgo(uint32_t at, char *out, size_t cap) {
  uint32_t s = (millis() - at) / 1000;
  if (s < 60) snprintf(out, cap, "now");
  else if (s < 3600) snprintf(out, cap, "%lum", (unsigned long)(s / 60));
  else if (s < 86400) snprintf(out, cap, "%luh", (unsigned long)(s / 3600));
  else snprintf(out, cap, "%lud", (unsigned long)(s / 86400));
}

// ---- drawing ----
uint32_t mix(uint32_t a, uint32_t b, float t) {
  int ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
  int br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
  int r = ar + (int)((br - ar) * t);
  int g = ag + (int)((bg - ag) * t);
  int bl = ab + (int)((bb - ab) * t);
  return (uint32_t)(r << 16 | g << 8 | bl);
}
uint32_t dim(uint32_t c) { return mix(0x000000, c, 0.6f); }  // 60% opacity

// chrome: #FFFFFF 0%, #ECE8F0 46%, #B9B3C3 54%, #F2EFF5 100%
uint32_t chromeAt(float t) {
  if (t < 0.46f) return mix(0xFFFFFF, 0xECE8F0, t / 0.46f);
  if (t < 0.54f) return mix(0xECE8F0, 0xB9B3C3, (t - 0.46f) / 0.08f);
  return mix(0xB9B3C3, 0xF2EFF5, (t - 0.54f) / 0.46f);
}

void drawChromePill(int x, int y, int w, int h) {
  canvas.fillSmoothRoundRect(x, y, w, h, h / 2, PILL_EDGE);  // 1 px edge
  float rr = h / 2.0f - 1;
  for (int yy = 1; yy < h - 1; yy++) {
    float dy = fabsf(yy + 0.5f - h / 2.0f);
    int inset = dy >= rr ? (int)rr : (int)ceilf(rr - sqrtf(rr * rr - dy * dy));
    int wi = w - 2 - 2 * inset;
    if (wi > 0) canvas.drawFastHLine(x + 1 + inset, y + yy, wi, chromeAt(yy / (float)(h - 1)));
  }
}

void drawPixelArt(const char *const *rows, int n, int x, int y, int s) {
  for (int r = 0; r < n; r++)
    for (int c = 0; rows[r][c]; c++) {
      uint32_t col;
      switch (rows[r][c]) {
        case 'R': col = 0xE8202E; break;
        case 'W': col = 0xFFFFFF; break;
        case 'S': col = 0x7A4A2A; break;
        case 'L': col = 0x5BBF5A; break;
        case 'K': col = 0x2A0A0D; break;
        case 'P': col = 0xFFB3C0; break;
        default: continue;
      }
      canvas.fillRect(x + c * s, y + r * s, s, s, col);
    }
}

// 4-point sparkle
void drawSparkle(int cx, int cy, int r, uint32_t col) {
  int k = r * 28 / 100;
  canvas.fillTriangle(cx, cy - r, cx - k, cy, cx + k, cy, col);
  canvas.fillTriangle(cx, cy + r, cx - k, cy, cx + k, cy, col);
  canvas.fillTriangle(cx - r, cy, cx, cy - k, cx, cy + k, col);
  canvas.fillTriangle(cx + r, cy, cx, cy - k, cx, cy + k, col);
}

void drawHeart(int cx, int cy, float s, uint32_t col) {  // ~18s x 16s
  auto S = [&](float v) { return (int)lroundf(v * s); };
  canvas.fillSmoothCircle(cx - S(4), cy - S(2), S(5), col);
  canvas.fillSmoothCircle(cx + S(4), cy - S(2), S(5), col);
  canvas.fillTriangle(cx - S(9), cy, cx + S(9), cy, cx, cy + S(8), col);
}

// app icons: 0 chat, 1 calendar, 2 envelope, 3 phone
int iconFor(uint8_t category) {
  if (category == 5) return 1;
  if (category == 6) return 2;
  if (category >= 1 && category <= 3) return 3;
  return 0;
}
void drawIcon(int kind, int cx, int cy, float s, uint32_t col, uint32_t bg) {
  auto S = [&](float v) { return (int)lroundf(v * s); };
  switch (kind) {
    case 1:  // calendar
      canvas.fillSmoothRoundRect(cx - S(7), cy - S(6), S(14), S(13), S(2), col);
      canvas.fillRect(cx - S(5), cy - S(1), S(10), S(6), bg);
      break;
    case 2:  // envelope
      canvas.fillRect(cx - S(8), cy - S(5), S(16), S(11), col);
      canvas.fillTriangle(cx - S(6), cy - S(3), cx + S(6), cy - S(3), cx, cy + S(2), bg);
      break;
    case 3:  // phone
      canvas.fillSmoothRoundRect(cx - S(4), cy - S(8), S(8), S(16), S(2), col);
      canvas.fillRect(cx - S(2), cy - S(5), S(4), S(9), bg);
      break;
    default:  // chat bubble
      canvas.fillSmoothRoundRect(cx - S(8), cy - S(7), S(16), S(11), S(3), col);
      canvas.fillTriangle(cx - S(5), cy + S(3), cx - S(5), cy + S(8), cx, cy + S(3), col);
      break;
  }
}

// app chip (list cards)
void drawChip(int x, int y, int size, uint8_t category, float fade) {
  int kind = iconFor(category);
  bool altChip = (kind == 1 || kind == 2);
  uint32_t bg = altChip ? TC.alt : TC.accent;
  uint32_t ink = altChip ? TC.altInk : TC.accentInk;
  if (fade < 1) {
    bg = mix(0x000000, bg, fade);
    ink = mix(0x000000, ink, fade);
  }
  canvas.fillSmoothRoundRect(x, y, size, size, size * 3 / 10, bg);
  drawIcon(kind, x + size / 2, y + size / 2, size / 28.0f, ink, bg);
}

// round glossy chip (open note)
void drawBubbleChip(int cx, int cy, int r, uint8_t category) {
  canvas.fillSmoothCircle(cx, cy, r, TC.b3);
  canvas.fillSmoothCircle(cx - r / 6, cy - r / 5, r * 3 / 4, TC.b2);
  canvas.fillSmoothCircle(cx - r / 4, cy - r / 3, r * 2 / 5, TC.b1);
  canvas.fillSmoothCircle(cx - r / 3, cy - r / 2 + 2, r / 7, (uint32_t)0xFFFFFF);
  drawIcon(iconFor(category), cx, cy + 2, r / 16.0f, TC.bubbleInk, TC.b2);
}

#define PAGE_COUNT 4  // clock, sudoku, photos, notes
void drawPageDots(int active, int y) {
  int x = CX - (20 + (PAGE_COUNT - 1) * 18) / 2;
  for (int i = 0; i < PAGE_COUNT; i++) {
    if (i == active) {
      canvas.fillSmoothRoundRect(x, y - 4, 20, 8, 4, TC.accent);
      x += 30;
    } else {
      canvas.fillSmoothCircle(x + 4, y, 4, DOT_GREY);
      x += 18;
    }
  }
}

// 5x7 clock digits
const uint8_t BIG_DIGITS[10][7] = {
  { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },  // 0
  { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },  // 1
  { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F },  // 2
  { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E },  // 3
  { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 },  // 4
  { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E },  // 5
  { 0x0E, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x0E },  // 6
  { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },  // 7
  { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E },  // 8
  { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E },  // 9
};

void drawBigTimePass(const char *t, int x, int y, int s, uint32_t col) {
  for (; *t; t++) {
    if (*t == ':') {
      canvas.fillRect(x, y + 2 * s, s, s, col);
      canvas.fillRect(x, y + 4 * s, s, s, col);
      x += 2 * s;
    } else if (*t >= '0' && *t <= '9') {
      const uint8_t *rows = BIG_DIGITS[*t - '0'];
      for (int r = 0; r < 7; r++)
        for (int c = 0; c < 5; c++)
          if (rows[r] & (0x10 >> c)) canvas.fillRect(x + c * s, y + r * s, s, s, col);
      x += 6 * s;
    }
  }
}

// one digit centered on (cx, cy), s px per block
void drawBlockDigit(int d, int cx, int cy, int s, uint32_t col) {
  const uint8_t *rows = BIG_DIGITS[d];
  int x = cx - 5 * s / 2, y = cy - 7 * s / 2;
  for (int r = 0; r < 7; r++)
    for (int c = 0; c < 5; c++)
      if (rows[r] & (0x10 >> c)) canvas.fillRect(x + c * s, y + r * s, s, s, col);
}

// "10:42" centered on cx, with drop shadow
void drawBigTime(const char *t, int cx, int y, int s, uint32_t ink, uint32_t shadow, int off) {
  int cols = -1;  // no gap after last char
  for (const char *p = t; *p; p++) cols += (*p == ':') ? 2 : 6;
  int x = cx - cols * s / 2;
  drawBigTimePass(t, x + off, y + off, s, shadow);
  drawBigTimePass(t, x, y, s, ink);
}

// text with block digits (pixelify 2/5/8 blur when small)
// s = px per block, 3 for 26-28 px text
int clearTextWidth(const char *t, int s) {
  int w = 0;
  char one[2] = { 0, 0 };
  for (; *t; t++) {
    if (*t >= '0' && *t <= '9') w += 6 * s;
    else {
      one[0] = *t;
      w += canvas.textWidth(one);
    }
  }
  return w;
}

void drawClearText(const char *t, int cx, int baseline, int s, uint32_t col) {  // centered on cx
  int x = cx - clearTextWidth(t, s) / 2;
  char one[2] = { 0, 0 };
  canvas.setTextColor(col);
  canvas.setTextDatum(baseline_left);
  for (; *t; t++) {
    if (*t >= '0' && *t <= '9') {
      drawBlockDigit(*t - '0', x + s / 2 + 5 * s / 2, baseline - 7 * s / 2, s, col);
      x += 6 * s;
    } else {
      one[0] = *t;
      canvas.drawString(one, x, baseline);
      x += canvas.textWidth(one);
    }
  }
  canvas.setTextDatum(baseline_center);
}

// ---- screens ----
void drawClockFace() {
  static const char *WEEKDAYS[] = { "sun", "mon", "tue", "wed", "thu", "fri", "sat" };
  static const char *MONTHS[] = { "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec" };

  canvas.fillScreen((uint32_t)0x000000);

  // status row: heart = iphone connected, then note count or "pair me"
  char status[16] = "";
  if (unread > 0) snprintf(status, sizeof(status), "%d new", unread);
  else if (!bonded) snprintf(status, sizeof(status), "pair me");
  canvas.setFont(&Pixelify28);
  int sw = status[0] ? canvas.textWidth(status) : 0;
  int rowW = 24 + (sw ? 10 + sw : 0);
  int hx = CX - rowW / 2 + 12;
  drawHeart(hx, 58, 1.3f, phoneReady ? TC.accent : DOT_GREY);
  if (sw) {
    canvas.setTextColor(TC.soft);
    canvas.setTextDatum(baseline_left);
    canvas.drawString(status, hx + 12 + 10, 70);
  }

  // date pill
  canvas.setFont(&Pixelify30);
  canvas.setTextColor(PILL_TEXT);
  canvas.setTextDatum(baseline_left);
  char left[8], right[12];
  if (clockOk && !clockLost) {
    snprintf(left, sizeof(left), "%s", WEEKDAYS[nowTime.weekday % 7]);
    snprintf(right, sizeof(right), "%s %d", MONTHS[(nowTime.month + 11) % 12], nowTime.day);
  } else {
    snprintf(left, sizeof(left), "time");
    snprintf(right, sizeof(right), "%s", clockOk ? "not set" : "no chip");
  }
  int space = canvas.textWidth(" ");
  int dotW = 6;
  int textW = canvas.textWidth(left) + space + dotW + space + canvas.textWidth(right);
  int pillW = textW + 44, pillX = CX - pillW / 2;
  drawChromePill(pillX, 84, pillW, 46);
  int tx = pillX + 22, base = 118;
  canvas.drawString(left, tx, base);
  tx += canvas.textWidth(left) + space;
  canvas.fillRect(tx, base - 12, dotW, dotW, PILL_TEXT);
  tx += dotW + space;
  canvas.drawString(right, tx, base);

  // time, 16 px blocks
  char hhmm[8];
  if (clockOk && !clockLost) {
    int h12 = nowTime.hour % 12;
    if (h12 == 0) h12 = 12;
    snprintf(hhmm, sizeof(hhmm), "%d:%02d", h12, nowTime.minute);
  } else {
    snprintf(hhmm, sizeof(hhmm), "0:00");
  }
  drawBigTime(hhmm, CX, 148, 16, TC.ink, TC.shadow, 6);

  // character row at y 330: deco, character, deco
  const CharacterImage &ch = CHARACTERS[CHARM];
  const int rowY = 330;
  int leftW = (CHARM == THEME_KITTY) ? 27 : 30;
  int rightW = (CHARM == THEME_KITTY) ? 21 : 20;
  int cw = leftW + 18 + ch.w + 18 + rightW;
  int x = CX - cw / 2;
  if (CHARM == THEME_KITTY) drawPixelArt(APPLE_BIG, 9, x, rowY - 13, 3);
  else drawSparkle(x + 15, rowY, 15, TC.accent);
  x += leftW + 18;
  canvas.pushImage(x, rowY - ch.h / 2, ch.w, ch.h, (const lgfx::rgb565_t *)ch.data);
  x += ch.w + 18;
  if (CHARM == THEME_KITTY) drawPixelArt(APPLE_SMALL, 7, x, rowY - 10, 3);
  else drawSparkle(x + 10, rowY, 10, TC.soft);

  drawPageDots(0, 402);
}

// next note, dimmed
void drawPeekCard(const Note &n, int y) {
  const int x = 83, w = 300, h = 70;
  canvas.fillSmoothRoundRect(x, y, w, h, 22, dim(TC.cardLine));
  canvas.fillSmoothRoundRect(x + 1, y + 1, w - 2, h - 2, 21, dim(TC.card));
  drawChip(x + 16, y + 16, 38, n.category, 0.6f);
  char when[8], line[120];
  timeAgo(n.at, when, sizeof(when));
  canvas.setFont(&Pixelify26);
  int tw = canvas.textWidth(when);
  canvas.setTextDatum(baseline_left);
  canvas.setTextColor(dim(TC.muted));
  canvas.drawString(when, x + w - 18 - tw, y + 44);
  canvas.setFont(&Pixelify28);
  if (n.msg[0]) snprintf(line, sizeof(line), "%s: %s", n.title[0] ? n.title : n.app, n.msg);
  else snprintf(line, sizeof(line), "%s", n.title[0] ? n.title : n.app);
  fitText(line, w - 16 - 38 - 12 - tw - 12 - 18);
  canvas.setTextColor(dim(TC.ink));
  canvas.drawString(line, x + 16 + 38 + 12, y + 45);
}

// selected note: title + 2 lines
void drawSelectedCard(const Note &n) {
  const int x = 38, y = 104, w = 390, h = 180;
  canvas.fillSmoothRoundRect(x, y, w, h, 30, TC.accent);
  canvas.fillSmoothRoundRect(x + 3, y + 3, w - 6, h - 6, 27, TC.cardHi);
  drawChip(x + 24, y + 22, 48, n.category, 1);
  char when[8], title[64];
  timeAgo(n.at, when, sizeof(when));
  canvas.setFont(&Pixelify26);
  int tw = canvas.textWidth(when);
  canvas.setTextDatum(baseline_left);
  canvas.setTextColor(TC.muted);
  canvas.drawString(when, x + w - 26 - tw, y + 55);
  canvas.setFont(&PixelifyBold36);
  snprintf(title, sizeof(title), "%s", n.title[0] ? n.title : n.app);
  fitText(title, w - 24 - 48 - 14 - tw - 14 - 26);
  canvas.setTextColor(TC.ink);
  canvas.drawString(title, x + 24 + 48 + 14, y + 58);
  canvas.setFont(&Pixelify32);
  canvas.setTextColor(TC.body);
  char lines[2][64];
  int count = wrapText(n.msg[0] ? n.msg : n.app, w - 50, lines, 2);
  for (int i = 0; i < count; i++) canvas.drawString(lines[i], x + 25, y + 114 + i * 40);
}

void drawNotesList() {
  canvas.fillScreen((uint32_t)0x000000);
  canvas.setFont(&Pixelify30);
  int lw = canvas.textWidth("notes");
  int gx = CX - (lw + 34) / 2;
  drawHeart(gx + 12, 68, 1.3f, TC.accent);
  canvas.setTextColor(TC.soft);
  canvas.setTextDatum(baseline_left);
  canvas.drawString("notes", gx + 34, 80);

  if (noteCount == 0) {
    canvas.setTextDatum(baseline_center);
    canvas.setFont(&Pixelify32);
    canvas.setTextColor(TC.soft);
    canvas.drawString("no notes yet", CX, 222);
    canvas.setFont(&Pixelify26);
    canvas.setTextColor(TC.muted);
    if (!bonded) {
      canvas.drawString("pair it with the", CX, 264);
      canvas.drawString("nrf connect app", CX, 296);
    } else if (!phoneReady) {
      canvas.drawString("iphone not connected", CX, 264);
    }
  } else {
    drawSelectedCard(notes[listSel]);
    if (listSel + 1 < noteCount) drawPeekCard(notes[listSel + 1], 298);
  }
  drawPageDots(3, 402);
}

void drawNoteDetail() {
  canvas.fillScreen((uint32_t)0x000000);
  if (noteCount == 0) return;
  const Note &n = notes[noteSel];
  drawBubbleChip(CX, 80, 38, n.category);

  char when[8], head[48], title[64];
  timeAgo(n.at, when, sizeof(when));
  snprintf(head, sizeof(head), "%s - %s", n.app, when);
  canvas.setFont(&Pixelify28);
  canvas.setTextDatum(baseline_center);
  canvas.setTextColor(TC.muted);
  canvas.drawString(head, CX, 156);

  canvas.setFont(&PixelifyBold48);
  snprintf(title, sizeof(title), "%s", n.title[0] ? n.title : n.app);
  fitText(title, 380);
  canvas.setTextColor(TC.shadow);
  canvas.drawString(title, CX + 4, 210 + 4);
  canvas.setTextColor(TC.ink);
  canvas.drawString(title, CX, 210);

  canvas.setFont(&Pixelify36);
  canvas.setTextColor(TC.body);
  char lines[3][64];
  int count = wrapText(n.msg, 380, lines, 3);
  for (int i = 0; i < count; i++) canvas.drawString(lines[i], CX, 258 + i * 44);

  canvas.setFont(&Pixelify26);
  canvas.setTextColor(TC.soft);
  canvas.drawString("clear", 150, 394);
  canvas.drawString("notes", 233, 424);
  canvas.drawString("next", 316, 394);
}

void drawScreen() {
  switch (screen) {
    case SCR_NOTES: drawNotesList(); break;
    case SCR_NOTE: drawNoteDetail(); break;
    case SCR_SUDOKU: drawSudokuPage(); break;
    case SCR_SDK_BOARD: drawSudokuBoard(); break;
    case SCR_SDK_BOX: drawSudokuBox(); break;
    case SCR_SDK_WIN: drawSudokuWin(); break;
    case SCR_PHOTOS: drawPhotosPage(); break;
    case SCR_GALLERY: drawGallery(); break;
    case SCR_UPLOAD: drawUploadScreen(); break;
    default: drawClockFace(); break;
  }
}

// push psram frame in strips via internal ram
#define STRIP_H 24
lgfx::swap565_t *strip = nullptr;
void pushFrame() {
  if (!strip) strip = (lgfx::swap565_t *)heap_caps_malloc(W * STRIP_H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  auto src = (lgfx::swap565_t *)canvas.getBuffer();
  if (!strip || !src) return;
  lcd.startWrite();
  for (int y = 0; y < H; y += STRIP_H) {
    int h = min(STRIP_H, H - y);
    memcpy(strip, src + y * W, W * h * 2);
    lcd.pushImage(0, y, W, h, strip);
  }
  lcd.endWrite();
}

// ---- sleep / wake ----
// off = black frame at brightness 0 (amoled black = off).
// panel sleep mode didn't wake reliably.
void screenOff() {
  canvas.fillScreen((uint32_t)0x000000);
  pushFrame();
  lcd.setBrightness(0);
  awake = false;
}

void screenOn(uint32_t now) {
  awake = true;
  lastInput = now;
  drawScreen();  // draw before raising brightness
  pushFrame();
  needRedraw = false;
  lcd.setBrightness(BRIGHTNESS);
}

// ---- notes ----
void openList() {
  screen = SCR_NOTES;
  listSel = 0;
  unread = 0;
  needRedraw = true;
}

void removeNoteAt(int i) {
  if (i < 0 || i >= noteCount) return;
  for (int k = i; k < noteCount - 1; k++) notes[k] = notes[k + 1];
  noteCount--;
  if (listSel >= noteCount) listSel = noteCount > 0 ? noteCount - 1 : 0;
  if (noteSel >= noteCount) noteSel = noteCount > 0 ? noteCount - 1 : 0;
  if (unread > noteCount) unread = noteCount;
  if (noteCount == 0 && screen == SCR_NOTE) screen = SCR_NOTES;
  needRedraw = true;
}

void removeNoteUid(uint32_t uid) {
  for (int i = 0; i < noteCount; i++)
    if (notes[i].uid == uid) {
      removeNoteAt(i);
      return;
    }
}

void addNote(const Note &n, uint8_t eventId) {
  if (eventId == 1) {  // modified: update in place
    for (int i = 0; i < noteCount; i++)
      if (notes[i].uid == n.uid) {
        notes[i] = n;
        needRedraw = true;
        return;
      }
  }
  int keep = noteCount < MAX_NOTES ? noteCount : MAX_NOTES - 1;
  for (int k = keep; k > 0; k--) notes[k] = notes[k - 1];
  notes[0] = n;
  noteCount = keep + 1;
  if (screen == SCR_NOTE && noteSel + 1 < noteCount) noteSel++;  // keep open note
  if (screen == SCR_NOTES && noteCount > 1 && listSel + 1 < noteCount) listSel++;
  needRedraw = true;

  bool preexisting = n.flags & 0x04;  // existed before connect
  bool silent = n.flags & 0x01;
  if (eventId == 0 && !preexisting && !silent && screen != SCR_UPLOAD) {  // new: wake and show
    unread++;
    screen = SCR_NOTE;
    noteSel = 0;
    if (!awake) screenOn(millis());
    else lastInput = millis();
  }
}

// ---- ble: time + notifications ----
class PhoneCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *s, NimBLEConnInfo &info) override {
    bleHandle = info.getConnHandle();
    bleSecure = info.isEncrypted();
    bleSetupNeeded = true;
    bleConnected = true;
    NimBLEDevice::startSecurity(info.getConnHandle());  // pair / re-encrypt
  }
  void onDisconnect(NimBLEServer *s, NimBLEConnInfo &info, int reason) override {
    bleConnected = false;
    bleSecure = false;
    bleSetupNeeded = false;
    bleHandle = 0xFFFF;
  }
  void onAuthenticationComplete(NimBLEConnInfo &info) override {
    if (info.isEncrypted()) bleSecure = true;
  }
};

// ble task callbacks: copy data, handled in loop()
static void onNotificationSource(NimBLERemoteCharacteristic *c, uint8_t *d, size_t n, bool isNotify) {
  if (n < 8) return;
  AncsEvent e;
  e.eventId = d[0];
  e.flags = d[1];
  e.category = d[2];
  e.uid = (uint32_t)d[4] | ((uint32_t)d[5] << 8) | ((uint32_t)d[6] << 16) | ((uint32_t)d[7] << 24);
  xQueueSend(ancsQueue, &e, 0);
}

static void onDataSource(NimBLERemoteCharacteristic *c, uint8_t *d, size_t n, bool isNotify) {
  portENTER_CRITICAL(&dsMux);
  size_t room = sizeof(dsBuf) - dsLen;
  if (n > room) n = room;
  memcpy(dsBuf + dsLen, d, n);
  dsLen += n;
  portEXIT_CRITICAL(&dsMux);
}

static void onCurrentTime(NimBLERemoteCharacteristic *c, uint8_t *d, size_t n, bool isNotify) {
  if (n < 7) return;
  portENTER_CRITICAL(&ctsMux);
  memcpy(ctsBuf, d, n < sizeof(ctsBuf) ? n : sizeof(ctsBuf));
  ctsPending = true;
  portEXIT_CRITICAL(&ctsMux);
}

void bleStart() {
  ancsQueue = xQueueCreate(24, sizeof(AncsEvent));
  NimBLEDevice::init(charmName);
  NimBLEDevice::setSecurityAuth(true, false, true);  // bond, just works, secure connections
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  NimBLEDevice::setPower(3);  // dBm, low (phone is close)
  bonded = NimBLEDevice::getNumBonds() > 0;

  bleServer = NimBLEDevice::createServer();
  bleServer->setCallbacks(new PhoneCallbacks());
  bleServer->advertiseOnDisconnect(true);

  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  NimBLEAdvertisementData advData;
  advData.setFlags(0x06);
  // solicit ancs so ios lists the charm
  const uint8_t solicit[18] = { 17, 0x15, 0xD0, 0x00, 0x2D, 0x12, 0x1E, 0x4B, 0x0F, 0xA4, 0x99, 0x4E, 0xCE, 0xB5, 0x31, 0xF4, 0x05, 0x79 };
  advData.addData(solicit, sizeof(solicit));
  NimBLEAdvertisementData scanData;
  scanData.setName(charmName);
  adv->setAdvertisementData(advData);
  adv->setScanResponseData(scanData);
  adv->enableScanResponse(true);
  adv->setMinInterval(800);   // 500 ms
  adv->setMaxInterval(1600);  // 1 s
  adv->start();
}

// after connect + encryption
bool phoneSetup() {
  NimBLEClient *client = bleServer->getClient((uint16_t)bleHandle);
  if (!client) return false;

  // time (cts)
  NimBLERemoteService *cts = client->getService("1805");
  if (cts) {
    NimBLERemoteCharacteristic *ct = cts->getCharacteristic("2A2B");
    if (ct) {
      NimBLEAttValue v = ct->readValue();
      applyPhoneTime(v.data(), v.length());
      if (ct->canNotify()) ct->subscribe(true, onCurrentTime);
    }
  }

  // notifications (ancs)
  NimBLERemoteService *ancs = client->getService(ANCS_SERVICE);
  if (!ancs) return false;
  NimBLERemoteCharacteristic *ns = ancs->getCharacteristic(ANCS_NOTIF_SRC);
  NimBLERemoteCharacteristic *cp = ancs->getCharacteristic(ANCS_CONTROL);
  NimBLERemoteCharacteristic *ds = ancs->getCharacteristic(ANCS_DATA_SRC);
  if (!ns || !cp || !ds) return false;
  ancsControl = cp;
  if (!ds->subscribe(true, onDataSource)) return false;
  if (!ns->subscribe(true, onNotificationSource)) return false;

  phoneReady = true;
  bonded = true;
  // conn params: 120-150 ms, latency 4, 5 s timeout
  bleServer->updateConnParams((uint16_t)bleHandle, 96, 120, 4, 500);
  needRedraw = true;
  return true;
}

// data source: 0x00, uid (4), then [attr id, len (2), text] x3
// 1 = complete, 0 = partial, -1 = not ours
int parseAttributes(Note &out) {
  static uint8_t buf[sizeof(dsBuf)];
  size_t len;
  portENTER_CRITICAL(&dsMux);
  len = dsLen;
  memcpy(buf, dsBuf, len);
  portEXIT_CRITICAL(&dsMux);
  if (len < 5) return 0;
  if (buf[0] != 0x00) return -1;
  uint32_t uid = (uint32_t)buf[1] | ((uint32_t)buf[2] << 8) | ((uint32_t)buf[3] << 16) | ((uint32_t)buf[4] << 24);
  if (uid != fetchUid) return -1;
  memset(&out, 0, sizeof(out));
  char bundle[64] = "";
  size_t i = 5;
  for (int found = 0; found < 3; found++) {
    if (i + 3 > len) return 0;
    uint8_t id = buf[i];
    size_t alen = buf[i + 1] | (buf[i + 2] << 8);
    if (i + 3 + alen > len) return 0;
    const uint8_t *src = &buf[i + 3];
    if (id == 0) cleanText(src, alen, bundle, sizeof(bundle));
    else if (id == 1) cleanText(src, alen, out.title, sizeof(out.title));
    else if (id == 3) cleanText(src, alen, out.msg, sizeof(out.msg));
    i += 3 + alen;
  }
  appNameFor(bundle, out.app, sizeof(out.app));
  out.uid = uid;
  out.category = fetchCat;
  out.flags = fetchFlags;
  out.at = millis();
  return 1;
}

void ancsPoll(uint32_t now) {
  if (!phoneReady || !ancsControl) return;
  if (fetching) {
    Note n;
    int st = parseAttributes(n);
    if (st == 1) {
      fetching = false;
      addNote(n, fetchEvent);
    } else if (st < 0 || now - fetchStart > 3000) {
      fetching = false;
    }
    return;
  }
  AncsEvent e;
  if (xQueueReceive(ancsQueue, &e, 0) != pdTRUE) return;
  if (e.eventId == 2) {  // removed
    removeNoteUid(e.uid);
    return;
  }
  // added / modified: app id, title (63), message (159)
  portENTER_CRITICAL(&dsMux);
  dsLen = 0;
  portEXIT_CRITICAL(&dsMux);
  uint8_t req[] = { 0x00, (uint8_t)e.uid, (uint8_t)(e.uid >> 8), (uint8_t)(e.uid >> 16), (uint8_t)(e.uid >> 24), 0x00, 0x01, 63, 0x00, 0x03, 159, 0x00 };
  fetchUid = e.uid;
  fetchEvent = e.eventId;
  fetchFlags = e.flags;
  fetchCat = e.category;
  fetchStart = now;
  if (ancsControl->writeValue(req, sizeof(req), true)) fetching = true;
}

void blePoll(uint32_t now) {
  if (!bleConnected) {
    if (wasConnected) {
      wasConnected = false;
      phoneReady = false;
      ancsControl = nullptr;
      fetching = false;
      xQueueReset(ancsQueue);
      needRedraw = true;
    }
    return;
  }
  if (!wasConnected) {
    wasConnected = true;
    connectedAt = now;
    nextSetupTry = now + 500;
  }
  // once encrypted, or after 4 s (triggers pairing)
  if (bleSetupNeeded && now >= nextSetupTry && (bleSecure || now - connectedAt > 4000)) {
    if (phoneSetup()) bleSetupNeeded = false;
    else nextSetupTry = now + 3000;
  }
  if (ctsPending) {
    uint8_t d[10];
    portENTER_CRITICAL(&ctsMux);
    memcpy(d, ctsBuf, sizeof(d));
    ctsPending = false;
    portEXIT_CRITICAL(&ctsMux);
    applyPhoneTime(d, sizeof(d));
  }
  ancsPoll(now);
}

// ---- sudoku ----
// pixel apple for the solved screen
const char *APPLE_FRIEND[] = {
  "......SS.....",
  "......S.LL...",
  "..RRRRSRRRR..",
  ".RRRRRRRRRRR.",
  "RRWWRRRRRRRRR",
  "RRWRRRRRRRRRR",
  "RRRKRRRRRKRRR",
  "RRRKRRRRRKRRR",
  "RPPRRKRKRRPPR",
  "RRRRRRKRRRRRR",
  ".RRRRRRRRRRR.",
  "..RRRR.RRRR..",
};

int sdkCellIndex(int box, int k) { return ((box / 3) * 3 + k / 3) * 9 + (box % 3) * 3 + k % 3; }

bool sdkConflict(int i) {
  uint8_t v = sdkVal[i];
  if (!v) return false;
  int r = i / 9, c = i % 9, br = r / 3 * 3, bc = c / 3 * 3;
  for (int k = 0; k < 9; k++) {
    if (k != c && sdkVal[r * 9 + k] == v) return true;
    if (k != r && sdkVal[k * 9 + c] == v) return true;
  }
  for (int a = 0; a < 3; a++)
    for (int b = 0; b < 3; b++) {
      int j = (br + a) * 9 + bc + b;
      if (j != i && sdkVal[j] == v) return true;
    }
  return false;
}

bool sdkSolved() {
  for (int i = 0; i < 81; i++)
    if (!sdkVal[i] || sdkConflict(i)) return false;
  return true;
}

int sdkPercent() {
  int todo = 0, done = 0;
  for (int i = 0; i < 81; i++)
    if (!sdkGiven[i]) {
      todo++;
      if (sdkVal[i]) done++;
    }
  return todo ? done * 100 / todo : 100;
}

int sdkFirstOpen(int box) {
  for (int k = 0; k < 9; k++) {
    int i = sdkCellIndex(box, k);
    if (!sdkGiven[i] && !sdkVal[i]) return k;
  }
  for (int k = 0; k < 9; k++)
    if (!sdkGiven[sdkCellIndex(box, k)]) return k;
  return 4;
}

void sudokuSave() {
  Preferences p;
  p.begin("sudoku", false);
  uint8_t giv[81];
  for (int i = 0; i < 81; i++) giv[i] = sdkGiven[i];
  p.putBytes("val", sdkVal, 81);
  p.putBytes("giv", giv, 81);
  p.putUInt("ms", sdkMs);
  p.putBool("on", sdkActive);
  p.end();
}

void sudokuLoad() {
  Preferences p;
  p.begin("sudoku", true);
  uint8_t giv[81];
  bool ok = p.getBool("on", false) && p.getBytes("val", sdkVal, 81) == 81 && p.getBytes("giv", giv, 81) == 81;
  sdkMs = p.getUInt("ms", 0);
  p.end();
  sdkActive = ok;
  if (ok)
    for (int i = 0; i < 81; i++) sdkGiven[i] = giv[i];
}

void shuffleInts(int *a, int n) {
  for (int i = n - 1; i > 0; i--) {
    int j = esp_random() % (i + 1);
    int t = a[i];
    a[i] = a[j];
    a[j] = t;
  }
}

// random puzzle, shuffled: relabel digits, swap rows/cols within bands,
// swap bands, optional transpose. all keep it valid
void sudokuNew() {
  const char *src = SUDOKU_PUZZLES[esp_random() % SUDOKU_PUZZLE_COUNT];
  int digits[9] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
  shuffleInts(digits, 9);
  int rowMap[9], colMap[9];
  for (int pass = 0; pass < 2; pass++) {
    int *map = pass ? colMap : rowMap;
    int bands[3] = { 0, 1, 2 };
    shuffleInts(bands, 3);
    for (int b = 0; b < 3; b++) {
      int lines[3] = { 0, 1, 2 };
      shuffleInts(lines, 3);
      for (int k = 0; k < 3; k++) map[b * 3 + k] = bands[b] * 3 + lines[k];
    }
  }
  bool flip = esp_random() & 1;
  for (int r = 0; r < 9; r++)
    for (int c = 0; c < 9; c++) {
      int s = flip ? colMap[c] * 9 + rowMap[r] : rowMap[r] * 9 + colMap[c];
      int v = src[s] - '0';
      sdkVal[r * 9 + c] = v ? digits[v - 1] : 0;
      sdkGiven[r * 9 + c] = v != 0;
    }
  sdkMs = 0;
  sdkActive = true;
  sdkBox = 4;
  sdkCell = sdkFirstOpen(4);
  sudokuSave();
}

void sdkPlace(int d) {  // 1..9, 0 = clear
  int i = sdkCellIndex(sdkBox, sdkCell);
  if (sdkGiven[i]) return;
  sdkVal[i] = (d == 0 || sdkVal[i] == d) ? 0 : d;  // same digit again clears
  if (sdkSolved()) {
    sdkActive = false;
    sdkWinMs = sdkMs;
    screen = SCR_SDK_WIN;
  }
  sudokuSave();
  needRedraw = true;
}

void sudokuOpen() {  // continue or start new
  if (!sdkActive) sudokuNew();
  sdkCell = sdkFirstOpen(sdkBox);
  screen = SCR_SDK_BOARD;
  needRedraw = true;
}

// gingham border
void drawGinghamRing(int rIn) {
  const int sq = 16;
  uint32_t dark = TC.accent, mid = mix(TC.accent, 0xFFFFFF, 0.55f), light = 0xFFFFFF;
  for (int y = 0; y < H; y += sq)
    for (int x = 0; x < W; x += sq) {
      int dx = x + sq / 2 - CX, dy = y + sq / 2 - CX;
      if (dx * dx + dy * dy < (rIn - 14) * (rIn - 14)) continue;
      bool oddR = (y / sq) & 1, oddC = (x / sq) & 1;
      canvas.fillRect(x, y, sq, sq, (oddR && oddC) ? dark : (oddR || oddC) ? mid : light);
    }
  canvas.fillSmoothCircle(CX, CX, rIn + 3, TC.accent);
  canvas.fillSmoothCircle(CX, CX, rIn, (uint32_t)0x000000);
}

void drawGlossy(int cx, int cy, int r) {
  canvas.fillSmoothCircle(cx, cy, r, TC.b3);
  canvas.fillSmoothCircle(cx - r / 6, cy - r / 5, r * 3 / 4, TC.b2);
  canvas.fillSmoothCircle(cx - r / 4, cy - r / 3, r * 2 / 5, TC.b1);
  canvas.fillSmoothCircle(cx - r / 3, cy - r / 2 + 2, r / 7, (uint32_t)0xFFFFFF);
}

void drawPagePill(const char *t, int y) {  // pill button, top at y, 36 tall
  canvas.setFont(&Pixelify26);
  int w = canvas.textWidth(t) + 36;
  canvas.fillSmoothRoundRect(CX - w / 2, y, w, 36, 18, TC.cardLine);
  canvas.fillSmoothRoundRect(CX - w / 2 + 2, y + 2, w - 4, 32, 16, TC.card);
  canvas.setTextColor(TC.soft);
  canvas.setTextDatum(baseline_center);
  canvas.drawString(t, CX, y + 27);
}

void drawNewPuzzlePill() { drawPagePill("new puzzle", 358); }  // also the new-puzzle tap target

void drawSudokuPage() {
  canvas.fillScreen((uint32_t)0x000000);
  drawGinghamRing(206);
  drawGlossy(CX, 158, 78);
  for (int k = 0; k < 9; k++) {  // sudoku icon
    int x = CX - 41 + (k % 3) * 29, y = 158 - 41 + (k / 3) * 29;
    canvas.fillSmoothRoundRect(x, y, 24, 24, 6, k == 4 ? (uint32_t)0xFFFFFF : TC.bubbleInk);
  }
  canvas.setFont(&PixelifyBold48);
  canvas.setTextDatum(baseline_center);
  canvas.setTextColor(TC.shadow);
  canvas.drawString("sudoku", CX + 4, 298 + 4);
  canvas.setTextColor(TC.ink);
  canvas.drawString("sudoku", CX, 298);
  canvas.setFont(&Pixelify28);
  canvas.setTextColor(TC.soft);
  char sub[32];
  if (sdkActive) snprintf(sub, sizeof(sub), "continue - %d%%", sdkPercent());
  else snprintf(sub, sizeof(sub), "tap to start");
  drawClearText(sub, CX, 338, 3, TC.soft);
  if (sdkActive) drawNewPuzzlePill();
  drawPageDots(1, 418);
}

void drawSudokuBoard() {
  canvas.fillScreen((uint32_t)0x000000);
  if (CHARM == THEME_KITTY) drawPixelArt(APPLE_BIG, 9, CX - 13, 32, 3);
  else drawSparkle(CX, 46, 14, TC.accent);
  for (int b = 0; b < 9; b++) {
    int bx = 74 + (b % 3) * 109, by = 74 + (b / 3) * 109;
    bool sel = b == sdkBox;
    canvas.fillSmoothRoundRect(bx, by, 100, 100, 14, sel ? TC.accent : TC.cardLine);
    canvas.fillSmoothRoundRect(bx + 3, by + 3, 94, 94, 12, sel ? TC.cardHi : TC.card);
    for (int k = 0; k < 9; k++) {
      int i = sdkCellIndex(b, k);
      if (!sdkVal[i]) continue;
      int cx = bx + 3 + 16 + (k % 3) * 31, cy = by + 3 + 16 + (k / 3) * 31;
      bool bad = !sdkGiven[i] && sdkConflict(i);
      if (bad) canvas.fillSmoothRoundRect(cx - 13, cy - 14, 26, 28, 6, TC.accent);
      drawBlockDigit(sdkVal[i], cx, cy, 3, sdkGiven[i] ? TC.ink : bad ? (uint32_t)0xFFFFFF : TC_USER);
    }
  }
  drawHeart(CX, 418, 1.3f, TC.accent);
}

// number ring: 1 bottom left, over the top, 9 bottom right
float sdkSlotAngle(int d) { return d == 0 ? 90.0f : fmodf(130.0f + 35.0f * (d - 1), 360.0f); }

void drawSudokuBox() {
  canvas.fillScreen((uint32_t)0x000000);
  int cur = sdkCellIndex(sdkBox, sdkCell);
  bool used[10] = { false };
  for (int k = 0; k < 9; k++) used[sdkVal[sdkCellIndex(sdkBox, k)]] = true;

  // 3x3 cells, 72 px
  for (int k = 0; k < 9; k++) {
    int i = sdkCellIndex(sdkBox, k);
    int x = 117 + (k % 3) * 80, y = 117 + (k / 3) * 80;
    bool sel = (i == cur) && !sdkGiven[i];
    bool bad = !sdkGiven[i] && sdkConflict(i);
    uint32_t bg = sdkGiven[i] ? TC.card : sdkVal[i] ? TC.cardHi : (uint32_t)0x0E0E0E;
    if (bad) bg = mix(0x000000, TC.accent, 0.55f);
    canvas.fillSmoothRoundRect(x, y, 72, 72, 16, sel ? TC.accent : TC.cardLine);
    canvas.fillSmoothRoundRect(x + 3, y + 3, 66, 66, 13, bg);
    if (sdkVal[i]) drawBlockDigit(sdkVal[i], x + 36, y + 36, 6, sdkGiven[i] ? TC.ink : bad ? (uint32_t)0xFFFFFF : TC_USER);
  }

  // number ring
  for (int d = 1; d <= 9; d++) {
    float a = sdkSlotAngle(d) * PI / 180.0f;
    int cx = CX + (int)lroundf(200 * cosf(a)), cy = CX + (int)lroundf(200 * sinf(a));
    if (sdkVal[cur] == d) canvas.fillSmoothCircle(cx, cy, 31, (uint32_t)0xFFFFFF);  // selected cell's number
    if (used[d]) {  // used in this box: dimmed
      canvas.fillSmoothCircle(cx, cy, 28, mix(0x000000, TC.b3, 0.35f));
      drawBlockDigit(d, cx, cy, 4, mix(0x000000, TC.ink, 0.45f));
    } else {
      drawGlossy(cx, cy, 28);
      drawBlockDigit(d, cx, cy, 4, TC.bubbleInk);
    }
  }
  // clear button
  canvas.fillSmoothCircle(CX, 433, 24, TC.cardLine);
  canvas.fillSmoothCircle(CX, 433, 21, TC.card);
  canvas.drawWideLine(CX - 8, 425, CX + 8, 441, 3.0f, TC.soft);
  canvas.drawWideLine(CX + 8, 425, CX - 8, 441, 3.0f, TC.soft);
}

void drawSudokuWin() {
  canvas.fillScreen((uint32_t)0x000000);
  drawGinghamRing(206);
  drawPixelArt(APPLE_FRIEND, 12, CX - 45, 98, 7);  // 91 x 84
  drawHeart(CX - 92, 132, 1.2f, TC.soft);
  drawHeart(CX + 96, 190, 0.9f, TC.soft);
  canvas.setFont(&PixelifyBold48);
  canvas.setTextDatum(baseline_center);
  canvas.setTextColor(TC.shadow);
  canvas.drawString("solved!", CX + 4, 270 + 4);
  canvas.setTextColor(TC.ink);
  canvas.drawString("solved!", CX, 270);
  char t[32];
  uint32_t s = sdkWinMs / 1000;
  snprintf(t, sizeof(t), "in %lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
  canvas.setFont(&Pixelify28);
  canvas.setTextColor(TC.soft);
  canvas.drawString(t, CX, 316);
  drawNewPuzzlePill();
}

// taps: board -> box, box -> cell or ring number
void sudokuTap(int x, int y) {
  if (screen == SCR_SUDOKU) {
    int dx = x - CX, dy = y - 158;
    if (sdkActive && y >= 352 && y <= 400 && abs(x - CX) < 110) {
      sudokuNew();
      screen = SCR_SDK_BOARD;
    } else if (dx * dx + dy * dy < 95 * 95 || (y > 250 && y < 350)) {
      sudokuOpen();
    }
  } else if (screen == SCR_SDK_BOARD) {
    int gx = x - 74, gy = y - 74;
    if (gx >= 0 && gy >= 0 && gx < 318 && gy < 318 && gx % 109 < 100 && gy % 109 < 100) {
      sdkBox = (gy / 109) * 3 + gx / 109;
      sdkCell = sdkFirstOpen(sdkBox);
      screen = SCR_SDK_BOX;
    }
  } else if (screen == SCR_SDK_BOX) {
    float dx = x - CX, dy = y - CX;
    if (dx * dx + dy * dy >= 160.0f * 160.0f) {  // ring: pick by angle
      float a = atan2f(dy, dx) * 180.0f / PI;
      if (a < 0) a += 360;
      int best = -1;
      float bestDiff = 21;
      for (int d = 0; d <= 9; d++) {
        float diff = fabsf(a - sdkSlotAngle(d));
        if (diff > 180) diff = 360 - diff;
        if (diff < bestDiff) {
          bestDiff = diff;
          best = d;
        }
      }
      if (best >= 0) sdkPlace(best);
    } else {
      int gx = x - 117, gy = y - 117;
      if (gx >= 0 && gy >= 0 && gx < 232 && gy < 232 && gx % 80 < 72 && gy % 80 < 72) {
        int k = (gy / 80) * 3 + gx / 80;
        if (!sdkGiven[sdkCellIndex(sdkBox, k)]) sdkCell = k;
      }
    }
  } else if (screen == SCR_SDK_WIN) {
    if (y >= 352 && y <= 400 && abs(x - CX) < 110) {
      sudokuNew();
      screen = SCR_SDK_BOARD;
    }
  }
  needRedraw = true;
}

// ---- photos ----
// stored in fatfs (~9.9 mb) under /p:
//   000012.jpg  466x466 photo
//   000013.dcv  clip: "DCV1", fps, frames, w, h (16 bytes), then
//               [4-byte length + jpeg] per frame
#define PHOTO_DIR "/p"
#define MAX_PHOTOS 400
#define IMG_BUF_SIZE (256 * 1024)
#define UP_BUF_SIZE (32 * 1024)
#define UPLOAD_IDLE_MS (5UL * 60 * 1000)  // upload mode times out after 5 min idle

const char *THEME_WORDS[] = { "bunny", "kitty", "star", "cloud", "crown" };

bool ffatOk = false;
uint32_t photoIds[MAX_PHOTOS];
bool photoVid[MAX_PHOTOS];
int photoCount = 0, galSel = 0;
uint32_t nextPhotoId = 1, galOverlayUntil = 0;
uint8_t *imgBuf = nullptr;

File vidFile;
uint32_t vidId = 0, vidFrameAt = 0;
uint16_t vidFps = 10, vidW = 233;

void photoPath(char *out, size_t cap, uint32_t id, bool vid) {
  snprintf(out, cap, PHOTO_DIR "/%06lu.%s", (unsigned long)id, vid ? "dcv" : "jpg");
}

// "000012.jpg" -> 12
bool parsePhotoName(const char *name, uint32_t &id, bool &vid) {
  const char *base = strrchr(name, '/');
  base = base ? base + 1 : name;
  if (strlen(base) != 10 || base[6] != '.') return false;
  id = 0;
  for (int i = 0; i < 6; i++) {
    if (base[i] < '0' || base[i] > '9') return false;
    id = id * 10 + (base[i] - '0');
  }
  if (!strcmp(base + 7, "jpg")) vid = false;
  else if (!strcmp(base + 7, "dcv")) vid = true;
  else return false;
  return id > 0;
}

void scanPhotos() {
  photoCount = 0;
  if (!ffatOk) return;
  File dir = FFat.open(PHOTO_DIR);
  if (!dir || !dir.isDirectory()) return;
  uint32_t maxId = 0;
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
    uint32_t id;
    bool vid;
    if (!f.isDirectory() && f.size() > 0 && parsePhotoName(f.name(), id, vid)) {
      if (id > maxId) maxId = id;
      int at = photoCount;
      if (photoCount == MAX_PHOTOS) {  // list full: keep newest
        if (id < photoIds[MAX_PHOTOS - 1]) at = -1;
        else at = MAX_PHOTOS - 1;
      } else photoCount++;
      if (at >= 0) {
        while (at > 0 && photoIds[at - 1] < id) {  // newest first
          photoIds[at] = photoIds[at - 1];
          photoVid[at] = photoVid[at - 1];
          at--;
        }
        photoIds[at] = id;
        photoVid[at] = vid;
      }
    }
    f.close();
  }
  dir.close();
  if (maxId + 1 > nextPhotoId) nextPhotoId = maxId + 1;
  if (galSel >= photoCount) galSel = 0;
}

int clipCount() {
  int n = 0;
  for (int i = 0; i < photoCount; i++) n += photoVid[i];
  return n;
}

size_t readWhole(const char *path) {  // whole file into imgBuf, returns size or 0
  if (!imgBuf) return 0;
  File f = FFat.open(path, FILE_READ);
  if (!f) return 0;
  size_t n = f.size();
  size_t got = (n > 0 && n <= IMG_BUF_SIZE) ? f.read(imgBuf, n) : 0;
  f.close();
  return got == n ? n : 0;
}

void closeVideo() {
  if (vidFile) vidFile.close();
  vidId = 0;
}

bool openVideo(uint32_t id) {
  closeVideo();
  char path[24];
  photoPath(path, sizeof(path), id, true);
  vidFile = FFat.open(path, FILE_READ);
  if (!vidFile) return false;
  uint8_t h[16];
  if (vidFile.read(h, 16) != 16 || memcmp(h, "DCV1", 4) != 0) {
    closeVideo();
    return false;
  }
  vidFps = h[4] | h[5] << 8;
  vidW = h[8] | h[9] << 8;
  if (vidFps < 1 || vidFps > 30) vidFps = 10;
  if (vidW < 16 || vidW > W) vidW = 233;
  vidId = id;
  return true;
}

size_t readVideoFrame() {  // next frame into imgBuf, loops
  if (!vidFile || !imgBuf) return 0;
  for (int tries = 0; tries < 2; tries++) {
    uint8_t l[4];
    if (vidFile.read(l, 4) == 4) {
      uint32_t n = (uint32_t)l[0] | (uint32_t)l[1] << 8 | (uint32_t)l[2] << 16 | (uint32_t)l[3] << 24;
      if (n > 0 && n <= IMG_BUF_SIZE && vidFile.read(imgBuf, n) == n) return n;
    }
    vidFile.seek(16);
  }
  return 0;
}

// newest photo (or clip frame) fit to radius r
bool drawNewestThumb(int cx, int cy, int r) {
  if (!photoCount || !imgBuf) return false;
  size_t n = 0;
  float srcW = W;
  if (photoVid[0]) {
    if (openVideo(photoIds[0])) {
      n = readVideoFrame();
      srcW = vidW;
    }
    closeVideo();
  } else {
    char path[24];
    photoPath(path, sizeof(path), photoIds[0], false);
    n = readWhole(path);
  }
  if (!n) return false;
  float sc = (2.0f * r + 2) / srcW;
  return canvas.drawJpg(imgBuf, n, cx - r - 1, cy - r - 1, 2 * r + 2, 2 * r + 2, 0, 0, sc, sc);
}

// round the thumbnail: colored ring, black outside
void ringMask(int cx, int cy, int r, int ring, uint32_t ringCol, int box) {
  float ro = r + ring;
  for (int y = cy - box; y <= cy + box; y++)
    for (int x = cx - box; x <= cx + box; x++) {
      float d = sqrtf((float)((x - cx) * (x - cx) + (y - cy) * (y - cy)));
      if (d < r - 0.5f) continue;
      uint32_t c;
      if (d < r + 0.5f) {
        auto p = canvas.readPixelRGB(x, y);
        c = mix((uint32_t)p.r << 16 | (uint32_t)p.g << 8 | p.b, ringCol, d - (r - 0.5f));
      } else if (d < ro - 0.5f) c = ringCol;
      else if (d < ro + 0.5f) c = mix(ringCol, 0x000000, d - (ro - 0.5f));
      else c = 0x000000;
      canvas.drawPixel(x, y, c);
    }
}

void drawPhotoIcon(int cx, int cy) {  // picture frame icon
  canvas.fillSmoothRoundRect(cx - 44, cy - 34, 88, 68, 12, TC.bubbleInk);
  canvas.fillSmoothRoundRect(cx - 36, cy - 26, 72, 52, 7, (uint32_t)0xFFFFFF);
  canvas.fillSmoothCircle(cx + 16, cy - 10, 8, TC.accent);
  canvas.fillTriangle(cx - 32, cy + 22, cx - 8, cy - 8, cx + 16, cy + 22, TC.bubbleInk);
  canvas.fillTriangle(cx + 2, cy + 22, cx + 17, cy + 4, cx + 32, cy + 22, TC.bubbleInk);
}

void drawPhotosPage() {
  canvas.fillScreen((uint32_t)0x000000);
  drawGinghamRing(206);
  if (drawNewestThumb(CX, 158, 78)) ringMask(CX, 158, 78, 4, TC.accent, 86);
  else {
    drawGlossy(CX, 158, 78);
    drawPhotoIcon(CX, 162);
  }
  canvas.setFont(&PixelifyBold48);
  canvas.setTextDatum(baseline_center);
  canvas.setTextColor(TC.shadow);
  canvas.drawString("photos", CX + 4, 298 + 4);
  canvas.setTextColor(TC.ink);
  canvas.drawString("photos", CX, 298);
  canvas.setFont(&Pixelify28);
  canvas.setTextColor(TC.soft);
  char sub[40];
  int clips = clipCount(), pics = photoCount - clips;
  if (!photoCount) snprintf(sub, sizeof(sub), "none yet");
  else if (!clips) snprintf(sub, sizeof(sub), "%d photo%s", pics, pics == 1 ? "" : "s");
  else if (!pics) snprintf(sub, sizeof(sub), "%d clip%s", clips, clips == 1 ? "" : "s");
  else snprintf(sub, sizeof(sub), "%d photo%s, %d clip%s", pics, pics == 1 ? "" : "s", clips, clips == 1 ? "" : "s");
  drawClearText(sub, CX, 338, 3, TC.soft);
  drawPagePill("add photos", 358);
  drawPageDots(2, 418);
}

// ---- gallery ----
void galleryOpen() {
  if (!photoCount) {
    uploadStart();
    return;
  }
  galSel = 0;
  screen = SCR_GALLERY;
  galOverlayUntil = millis() + 1500;
  needRedraw = true;
}

void galStep(int d) {
  if (!photoCount) return;
  galSel = (galSel + d + photoCount) % photoCount;
  galOverlayUntil = millis() + 1500;
  needRedraw = true;
}

void drawGallery() {
  canvas.fillScreen((uint32_t)0x000000);
  if (!photoCount) {
    screen = SCR_PHOTOS;
    drawPhotosPage();
    return;
  }
  uint32_t id = photoIds[galSel];
  size_t n = 0;
  float sc = 1;
  if (photoVid[galSel]) {
    vidFrameAt = millis();
    if (vidId == id || openVideo(id)) {
      n = readVideoFrame();
      sc = (float)W / vidW;
    }
  } else {
    closeVideo();
    char path[24];
    photoPath(path, sizeof(path), id, false);
    n = readWhole(path);
  }
  if (!n || !canvas.drawJpg(imgBuf, n, 0, 0, W, H, 0, 0, sc, sc)) {
    canvas.setFont(&Pixelify28);
    canvas.setTextDatum(baseline_center);
    canvas.setTextColor(TC.muted);
    canvas.drawString("can't open this one", CX, 242);
  }
  if (galOverlayUntil && millis() < galOverlayUntil) {  // "3 / 12" overlay
    char t[16];
    snprintf(t, sizeof(t), "%d / %d", galSel + 1, photoCount);
    canvas.setFont(&Pixelify26);
    int w = clearTextWidth(t, 3) + 32;
    canvas.fillSmoothRoundRect(CX - w / 2, 396, w, 36, 18, (uint32_t)0x000000);
    drawClearText(t, CX, 424, 3, (uint32_t)0xFFFFFF);
  }
}

// ---- upload mode: wifi ap + phone page ----
WebServer web(80);
DNSServer dns;
bool uploadOn = false, upRoutes = false, upError = false, upBusy = false, upFileOk = false, upIsVid = false, upFirst = false;
uint8_t upStep = 0;  // 0 waiting, 1 joined, 2 page open
int upAdded = 0, upStations = 0;
uint32_t upLastActivity = 0, upToastUntil = 0;
char wifiPass[12];
File upFile;
uint8_t *upBuf = nullptr;
size_t upBufLen = 0;

void makeWifiPass() {  // fixed 8-digit password per charm
  uint64_t mac = ESP.getEfuseMac();
  uint32_t h = (uint32_t)(mac ^ (mac >> 29)) * 2654435761u;
  h ^= h >> 15;
  h *= 2246822519u;
  h ^= h >> 13;
  snprintf(wifiPass, sizeof(wifiPass), "%08lu", (unsigned long)(h % 100000000UL));
}

void wifiQrText(char *out, size_t cap) {  // wifi join qr text
  char esc[70];
  int k = 0;
  for (const char *p = charmName; *p && k < 66; p++) {
    if (strchr("\;,:\"", *p)) esc[k++] = '\\';
    esc[k++] = *p;
  }
  esc[k] = 0;
  snprintf(out, cap, "WIFI:T:WPA;S:%s;P:%s;;", esc, wifiPass);
}

void upTouch() { upLastActivity = millis(); }

void handleRoot() {
  upTouch();
  if (upStep < 2) {
    upStep = 2;
    needRedraw = true;
  }
  web.sendHeader("Cache-Control", "no-store");
  web.send_P(200, "text/html", UPLOAD_PAGE);
}

void handleFont() {
  web.sendHeader("Cache-Control", "max-age=86400");
  web.send_P(200, "font/woff2", (const char *)PIXELIFY_WOFF2, PIXELIFY_WOFF2_LEN);
}

void handleList() {
  upTouch();
  scanPhotos();
  char name[70];
  int k = 0;
  for (const char *p = charmName; *p && k < 66; p++) {
    if (*p == '"' || *p == '\\') name[k++] = '\\';
    name[k++] = *p;
  }
  name[k] = 0;
  String j;
  j.reserve(200 + photoCount * 26);
  char tmp[200];
  snprintf(tmp, sizeof(tmp), "{\"name\":\"%s\",\"accent\":\"#%06lX\",\"soft\":\"#%06lX\",\"card\":\"#%06lX\",\"line\":\"#%06lX\",\"free\":%lu,\"items\":[",
           name, (unsigned long)TC.accent, (unsigned long)TC.soft, (unsigned long)TC.card, (unsigned long)TC.cardLine, (unsigned long)FFat.freeBytes());
  j += tmp;
  for (int i = 0; i < photoCount; i++) {
    snprintf(tmp, sizeof(tmp), "%s{\"f\":\"%06lu.%s\",\"v\":%d}", i ? "," : "", (unsigned long)photoIds[i], photoVid[i] ? "dcv" : "jpg", photoVid[i] ? 1 : 0);
    j += tmp;
  }
  j += "]}";
  web.sendHeader("Cache-Control", "no-store");
  web.send(200, "application/json", j);
}

bool argPhoto(char *path, size_t cap, uint32_t &id, bool &vid) {
  String f = web.arg("f");
  if (!parsePhotoName(f.c_str(), id, vid)) return false;
  photoPath(path, cap, id, vid);
  return true;
}

void handleThumb() {  // photo or clip first frame
  upTouch();
  uint32_t id;
  bool vid;
  char path[24];
  File f;
  if (argPhoto(path, sizeof(path), id, vid)) f = FFat.open(path, FILE_READ);
  if (!f) {
    web.send(404, "text/plain", "not found");
    return;
  }
  if (!vid) {
    web.streamFile(f, "image/jpeg");
    f.close();
    return;
  }
  uint8_t h[20];
  uint32_t n = 0;
  if (f.read(h, 20) == 20) n = (uint32_t)h[16] | (uint32_t)h[17] << 8 | (uint32_t)h[18] << 16 | (uint32_t)h[19] << 24;
  if (!upBuf || n == 0 || n > UP_BUF_SIZE || f.read(upBuf, n) != n) {
    f.close();
    web.send(404, "text/plain", "not found");
    return;
  }
  f.close();
  web.send_P(200, "image/jpeg", (const char *)upBuf, n);
}

void handleDelete() {
  upTouch();
  uint32_t id;
  bool vid;
  char path[24];
  if (argPhoto(path, sizeof(path), id, vid)) {
    if (vidId == id) closeVideo();
    FFat.remove(path);
  }
  scanPhotos();
  needRedraw = true;
  web.send(200, "application/json", "{\"ok\":true}");
}

bool upFlush() {
  if (upBufLen && upFile && upFile.write(upBuf, upBufLen) != upBufLen) upFileOk = false;
  upBufLen = 0;
  return upFileOk;
}

void handleUploadData() {  // chunked upload to up.tmp, renamed when complete
  HTTPUpload &u = web.upload();
  upTouch();
  if (u.status == UPLOAD_FILE_START) {
    upIsVid = u.filename.endsWith(".dcv");
    upFileOk = upBuf != nullptr && FFat.freeBytes() > 64 * 1024;
    upBufLen = 0;
    upFirst = true;
    FFat.remove(PHOTO_DIR "/up.tmp");
    if (upFileOk) upFile = FFat.open(PHOTO_DIR "/up.tmp", FILE_WRITE);
    if (!upFile) upFileOk = false;
    upBusy = true;
    drawUploadScreen();  // "getting it..."
    pushFrame();
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (!upFileOk) return;
    if (upFirst) {  // photos and clips only
      upFirst = false;
      bool good = u.currentSize >= 4 && (upIsVid ? memcmp(u.buf, "DCV1", 4) == 0 : (u.buf[0] == 0xFF && u.buf[1] == 0xD8));
      if (!good) {
        upFileOk = false;
        return;
      }
    }
    size_t done = 0;
    while (done < u.currentSize) {
      size_t k = min((size_t)UP_BUF_SIZE - upBufLen, (size_t)u.currentSize - done);
      memcpy(upBuf + upBufLen, u.buf + done, k);
      upBufLen += k;
      done += k;
      if (upBufLen == UP_BUF_SIZE && !upFlush()) return;
    }
  } else if (u.status == UPLOAD_FILE_END) {
    upFlush();
    bool ok = upFileOk && upFile && u.totalSize > 0;
    if (upFile) upFile.close();
    if (ok) {
      char path[24];
      photoPath(path, sizeof(path), nextPhotoId, upIsVid);
      ok = FFat.rename(PHOTO_DIR "/up.tmp", path);
      if (ok) {
        nextPhotoId++;
        upAdded++;
        upToastUntil = millis() + 4000;
      }
    }
    if (!ok) FFat.remove(PHOTO_DIR "/up.tmp");
    upFileOk = ok;
    upBusy = false;
    scanPhotos();
    needRedraw = true;
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    if (upFile) upFile.close();
    FFat.remove(PHOTO_DIR "/up.tmp");
    upFileOk = false;
    upBusy = false;
    needRedraw = true;
  }
}

void handleUploadDone() {
  upTouch();
  if (upFileOk) web.send(200, "application/json", "{\"ok\":true}");
  else if (FFat.freeBytes() < 300 * 1024) web.send(200, "application/json", "{\"ok\":false,\"err\":\"full\"}");
  else web.send(200, "application/json", "{\"ok\":false}");
}

void handleOther() {
  String u = web.uri();
  if (u == "/hotspot-detect.html" || u.endsWith("success.html")) {  // captive portal check
    web.send(200, "text/html", "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>");
    return;
  }
  if (u == "/generate_204" || u == "/gen_204" || u == "/favicon.ico") {
    web.send(204);
    return;
  }
  upTouch();
  web.sendHeader("Location", "http://192.168.4.1/");
  web.send(302, "text/plain", "");
}

void drawMessage(const char *a, const char *b) {
  canvas.fillScreen((uint32_t)0x000000);
  canvas.setTextDatum(baseline_center);
  canvas.setFont(&Pixelify32);
  canvas.setTextColor(TC.soft);
  canvas.drawString(a, CX, 226);
  if (b) {
    canvas.setFont(&Pixelify26);
    canvas.setTextColor(TC.muted);
    canvas.drawString(b, CX, 266);
  }
}

void uploadStart() {
  screen = SCR_UPLOAD;
  upStep = 0;
  upAdded = 0;
  upStations = 0;
  upError = upBusy = false;
  upToastUntil = 0;
  closeVideo();
  if (!ffatOk) {
    drawMessage("getting ready...", "only the first time");
    pushFrame();
    ffatOk = FFat.begin(true);  // format on first use
  }
  if (ffatOk && !FFat.exists(PHOTO_DIR)) FFat.mkdir(PHOTO_DIR);
  if (!upBuf) upBuf = (uint8_t *)heap_caps_malloc(UP_BUF_SIZE, MALLOC_CAP_SPIRAM);
  if (!ffatOk || !upBuf) {
    upError = true;
    needRedraw = true;
    return;
  }
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(charmName, wifiPass, 6, 0, 2);
  WiFi.setTxPower(WIFI_POWER_8_5dBm);  // phone is close
  dns.start(53, "*", WiFi.softAPIP());
  if (!upRoutes) {
    web.on("/", HTTP_GET, handleRoot);
    web.on("/font.woff2", HTTP_GET, handleFont);
    web.on("/list", HTTP_GET, handleList);
    web.on("/t", HTTP_GET, handleThumb);
    web.on("/del", HTTP_POST, handleDelete);
    web.on("/up", HTTP_POST, handleUploadDone, handleUploadData);
    web.onNotFound(handleOther);
    upRoutes = true;
  }
  web.begin();
  uploadOn = true;
  upLastActivity = millis();
  needRedraw = true;
}

void uploadStop() {
  if (uploadOn) {
    web.stop();
    dns.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    uploadOn = false;
  }
  if (upFile) upFile.close();
  upBusy = false;
  scanPhotos();
  screen = SCR_PHOTOS;
  needRedraw = true;
}

void uploadPoll(uint32_t now) {
  if (!uploadOn) return;
  dns.processNextRequest();
  web.handleClient();
  now = millis();
  int st = WiFi.softAPgetStationNum();
  if (st != upStations) {
    upStations = st;
    upLastActivity = now;
    if (st == 0) upStep = 0;
    else if (upStep == 0) upStep = 1;
    needRedraw = true;
  }
  if (upToastUntil && (int32_t)(now - upToastUntil) >= 0) {
    upToastUntil = 0;
    needRedraw = true;
  }
  lastInput = now;  // stay on during upload
  if (now - upLastActivity > UPLOAD_IDLE_MS) uploadStop();
}

void drawUploadScreen() {
  canvas.fillScreen((uint32_t)0x000000);
  canvas.setTextDatum(baseline_center);
  if (upError) {
    canvas.setFont(&Pixelify32);
    canvas.setTextColor(TC.soft);
    canvas.drawString("storage problem", CX, 200);
    canvas.setFont(&Pixelify26);
    canvas.setTextColor(TC.muted);
    canvas.drawString("in arduino pick the", CX, 244);
    drawClearText("9.9MB FATFS partition", CX, 276, 3, TC.muted);
    drawPagePill("back", 314);
    return;
  }
  if (upStep < 2) {  // qr: join wifi, then open page
    char text[120];
    if (upStep == 0) wifiQrText(text, sizeof(text));
    else snprintf(text, sizeof(text), "http://192.168.4.1/");
    canvas.setFont(&Pixelify30);
    canvas.setTextColor(TC.soft);
    canvas.drawString(upStep == 0 ? "1. join my wifi" : "2. open the page", CX, 76);
    canvas.fillSmoothRoundRect(CX - 125, 92, 250, 250, 22, (uint32_t)0xFFFFFF);
    canvas.qrcode(text, CX - 115, 102, 230);
    canvas.setFont(&Pixelify26);
    canvas.setTextColor(TC.soft);
    canvas.drawString("scan with your camera", CX, 382);
    char t[40];
    if (upStep == 0) snprintf(t, sizeof(t), "password %s", wifiPass);
    else snprintf(t, sizeof(t), "or go to 192.168.4.1");
    drawClearText(t, CX, 416, 3, TC.muted);
    return;
  }
  drawGlossy(CX, 150, 72);
  drawHeart(CX, 154, 2.8f, (uint32_t)0xFFFFFF);
  canvas.setFont(&PixelifyBold36);
  const char *title = upBusy ? "getting it..." : upToastUntil ? "added!" : "connected!";
  canvas.setTextColor(TC.shadow);
  canvas.drawString(title, CX + 3, 280 + 3);
  canvas.setTextColor(TC.ink);
  canvas.drawString(title, CX, 280);
  canvas.setFont(&Pixelify26);
  canvas.setTextColor(TC.muted);
  char sub[40];
  if (upAdded) snprintf(sub, sizeof(sub), "%d added so far", upAdded);
  else snprintf(sub, sizeof(sub), "pick photos on your phone");
  drawClearText(sub, CX, 318, 3, TC.muted);
  drawPagePill("done", 346);
}

// ---- input ----
// touch -> canvas coords
void touchToCanvas(int px, int py, int &x, int &y) {
  switch (SCREEN_ROTATION & 3) {
    case 0: x = px; y = py; break;
    case 1: x = py; y = W - 1 - px; break;
    case 2: x = W - 1 - px; y = H - 1 - py; break;
    default: x = H - 1 - py; y = px; break;
  }
}

bool isGameScreen(Screen s) { return s == SCR_SDK_BOARD || s == SCR_SDK_BOX || s == SCR_SDK_WIN; }
bool keepOnWake(Screen s) { return isGameScreen(s) || s == SCR_GALLERY; }  // wake returns here, not the clock

void buttonAction(int id) {
  switch (screen) {
    case SCR_CLOCK:  // clock -> sudoku -> photos -> notes
      if (id == B_RIGHT) screen = SCR_SUDOKU;
      else if (id == B_LEFT || id == B_MID) openList();
      break;
    case SCR_SUDOKU:
      if (id == B_LEFT) screen = SCR_CLOCK;
      else if (id == B_RIGHT) screen = SCR_PHOTOS;
      else if (id == B_MID) sudokuOpen();
      else screen = SCR_CLOCK;
      break;
    case SCR_PHOTOS:
      if (id == B_LEFT) screen = SCR_SUDOKU;
      else if (id == B_RIGHT) openList();
      else if (id == B_MID) galleryOpen();
      else screen = SCR_CLOCK;
      break;
    case SCR_GALLERY:
      if (id == B_LEFT) galStep(-1);
      else if (id == B_RIGHT) galStep(1);
      else if (id == B_MID) screen = SCR_PHOTOS;
      else screen = SCR_CLOCK;
      break;
    case SCR_UPLOAD:
      if (id == B_MID) uploadStop();
      else if (id == B_BOOT) {
        uploadStop();
        screen = SCR_CLOCK;
      }
      break;
    case SCR_SDK_BOARD:
      if (id == B_LEFT) sdkBox = (sdkBox + 8) % 9;
      else if (id == B_RIGHT) sdkBox = (sdkBox + 1) % 9;
      else if (id == B_MID) {
        sdkCell = sdkFirstOpen(sdkBox);
        screen = SCR_SDK_BOX;
      } else screen = SCR_SUDOKU;
      break;
    case SCR_SDK_BOX:
      if (id == B_LEFT || id == B_RIGHT) {
        sdkBox = (sdkBox + (id == B_LEFT ? 8 : 1)) % 9;
        sdkCell = sdkFirstOpen(sdkBox);
      } else if (id == B_MID) screen = SCR_SDK_BOARD;
      else screen = SCR_SUDOKU;
      break;
    case SCR_SDK_WIN:
      if (id == B_MID) {
        sudokuNew();
        screen = SCR_SDK_BOARD;
      } else screen = SCR_SUDOKU;
      break;
    case SCR_NOTES:
      if (id == B_MID) {
        if (noteCount > 0) {
          screen = SCR_NOTE;
          noteSel = listSel;
        }
      } else if (id == B_LEFT) {
        screen = SCR_PHOTOS;
      } else {
        screen = SCR_CLOCK;
      }
      break;
    case SCR_NOTE:
      if (id == B_LEFT) removeNoteAt(noteSel);  // clear note
      else if (id == B_MID) {
        screen = SCR_NOTES;
        listSel = noteSel;
      } else if (id == B_RIGHT) {
        if (noteSel + 1 < noteCount) noteSel++;
        else screen = SCR_CLOCK;
      } else screen = SCR_CLOCK;
      break;
  }
  needRedraw = true;
}

void pollButtons(uint32_t now) {
  for (int i = 0; i < 4; i++) {
    Btn &b = btns[i];
    bool isDown = digitalRead(b.pin) == LOW;
    if (isDown != b.down && now - b.changedAt > 30) {  // 30 ms debounce
      b.down = isDown;
      b.changedAt = now;
      lastInput = now;
      if (isDown) {
        b.downAt = now;
        b.longDone = false;
        b.consumed = false;
        if (!awake) {  // any button wakes
          if (!keepOnWake(screen)) screen = SCR_CLOCK;
          screenOn(now);
          b.consumed = true;
        } else if (i != B_MID) {  // left / right / boot: on press
          buttonAction(i);
          b.consumed = true;
        }
      } else if (i == B_MID && !b.consumed && !b.longDone) {  // mid: on release (hold = home)
        buttonAction(B_MID);
      }
    }
    if (i == B_MID && b.down && !b.longDone && !b.consumed && now - b.downAt >= 600) {  // hold mid: home
      b.longDone = true;
      if (isGameScreen(screen) && sdkActive) sudokuSave();
      if (screen == SCR_UPLOAD) uploadStop();
      screen = SCR_CLOCK;
      needRedraw = true;
    }
  }
  // hold left + right 3 s: restart
  Btn &l = btns[B_LEFT], &r = btns[B_RIGHT];
  if (l.down && r.down && now - (l.downAt > r.downAt ? l.downAt : r.downAt) >= 3000) ESP.restart();
}

void onGesture(int sx, int sy, int ex, int ey) {
  int dx = ex - sx, dy = ey - sy;
  bool tap = abs(dx) < 30 && abs(dy) < 30;
  if (screen == SCR_PHOTOS) {
    int bx = sx - CX, by = sy - 158;
    if (tap && sy >= 352 && sy <= 400 && abs(sx - CX) < 110) uploadStart();
    else if (tap && (bx * bx + by * by < 95 * 95 || (sy > 250 && sy < 350))) galleryOpen();
    needRedraw = true;
    return;
  }
  if (screen == SCR_GALLERY) {
    if (dx < -40 && abs(dx) > abs(dy)) galStep(1);  // next
    else if (dx > 40 && abs(dx) > abs(dy)) galStep(-1);
    else if (tap) galStep(0);  // show "3 / 12"
    return;
  }
  if (screen == SCR_UPLOAD) {
    if (tap && (upError ? (sy >= 308 && sy <= 356) : (upStep == 2 && sy >= 340 && sy <= 388)) && abs(sx - CX) < 110) uploadStop();
    return;
  }
  if (screen == SCR_SUDOKU || isGameScreen(screen)) {
    if (abs(dx) < 30 && abs(dy) < 30) sudokuTap(sx, sy);
    return;
  }
  if (screen == SCR_NOTES && noteCount > 0) {
    if (dy < -40) {  // older
      if (listSel + 1 < noteCount) listSel++;
    } else if (dy > 40) {  // newer
      if (listSel > 0) listSel--;
    } else if (abs(dx) < 30) {  // tap
      if (sy < 104) {
        if (listSel > 0) listSel--;
      } else if (sy > 290) {
        if (listSel + 1 < noteCount) listSel++;
      } else {
        screen = SCR_NOTE;
        noteSel = listSel;
      }
    }
  } else if (screen == SCR_NOTE && abs(dy) < 40 && abs(dx) < 40) {  // tap: back to list
    screen = SCR_NOTES;
    listSel = noteSel;
  }
  needRedraw = true;
}

void pollTouch(uint32_t now) {
  int32_t px, py;
  if (lcd.getTouch(&px, &py)) {
    int x, y;
    touchToCanvas(px, py, x, y);
    lastInput = now;
    if (!touching) {
      touching = true;
      tsx = tlx = x;
      tsy = tly = y;
      touchConsumed = false;
      if (!awake) {  // tap wakes
        if (!keepOnWake(screen)) screen = SCR_CLOCK;
        screenOn(now);
        touchConsumed = true;
      }
    } else {
      tlx = x;
      tly = y;
    }
  } else if (touching) {
    touching = false;
    if (!touchConsumed) onGesture(tsx, tsy, tlx, tly);
  }
}

void clockTick() {
  Clock c;
  bool lost = false;
  bool ok = rtcRead(c, lost);
  if (ok != clockOk || lost != clockLost || (ok && c.minute != shownMinute)) needRedraw = true;  // also updates "4m ago"
  clockOk = ok;
  clockLost = lost;
  if (ok) {
    nowTime = c;
    shownMinute = c.minute;
  }
}

// ---- startup test ----
void setStage(uint32_t s) {
  bootStage = s;
  bootMagic = 0xD1C4A12Du;
}

const char *resetName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_EXT: return "rst pin";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: return "stuck (int wdt)";
    case ESP_RST_TASK_WDT: return "stuck (task wdt)";
    case ESP_RST_WDT: return "stuck (wdt)";
    case ESP_RST_BROWNOUT: return "low power";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    default: return "other";
  }
}

void testScreen(uint32_t bg, uint32_t ink, const char *a, const char *b, const char *c, const char *d) {
  canvas.fillScreen(bg);
  canvas.setFont(&Pixelify30);
  canvas.setTextColor(ink);
  canvas.setTextDatum(baseline_center);
  const char *lines[] = { a, b, c, d };
  for (int i = 0; i < 4; i++)
    if (lines[i]) canvas.drawString(lines[i], CX, 170 + i * 48);
  pushFrame();
}

// ---- main ----
void setup() {
  uint32_t prevStage = (bootMagic == 0xD1C4A12Du && bootStage <= 5) ? bootStage : 0;
  esp_reset_reason_t why = esp_reset_reason();

  Serial.begin(115200);
  delay(300);
  Serial.println("\n[digicharm] booting");

  pinMode(PIN_LCD_EN, OUTPUT);
  digitalWrite(PIN_LCD_EN, HIGH);
  delay(20);
  for (auto &b : btns) pinMode(b.pin, INPUT_PULLUP);

  pinMode(PIN_TP_SDA, INPUT_PULLUP);  // check for stuck i2c lines
  pinMode(PIN_TP_SCL, INPUT_PULLUP);
  delayMicroseconds(50);
  int sda = digitalRead(PIN_TP_SDA), scl = digitalRead(PIN_TP_SCL);

  setStage(1);
  freeStuckI2C();
  bool ok = lcd.init();  // also starts shared i2c
  Serial.printf("[digicharm] lcd.init: %s\n", ok ? "ok" : "FAILED");
  lcd.setBrightness(BRIGHTNESS);

  setStage(2);
  canvas.setPsram(true);
  canvas.setColorDepth(16);
  if (!canvas.createSprite(W, H)) {
    while (true) { lcd.fillScreen((uint32_t)0xFF00FF); delay(400); lcd.fillScreen((uint32_t)0x000000); delay(400); }  // no psram: blink magenta
  }
  canvas.setRotation(SCREEN_ROTATION);

  if (BOOT_TEST) {
    char a[40], b[40], c[40];
    snprintf(a, sizeof(a), "reset: %s", resetName(why));
    snprintf(b, sizeof(b), "last boot: %s", STAGE_NAMES[prevStage]);
    snprintf(c, sizeof(c), "i2c lines: sda %d scl %d", sda, scl);
    testScreen(0xC00000, 0xFFFFFF, "startup test", a, b, c);
    delay(4000);
  }

  setStage(3);
  setClockFromBuildOnce();
  clockTick();
  if (BOOT_TEST) {
    testScreen(0x008000, 0xFFFFFF, "clock chip ok", clockOk ? "chip answered" : "chip did not answer", nullptr, nullptr);
    delay(1200);
  }

  sudokuLoad();

  if (CHARM_NAME[0]) snprintf(charmName, sizeof(charmName), "%s", CHARM_NAME);
  else snprintf(charmName, sizeof(charmName), "%s charm", THEME_WORDS[CHARM]);
  makeWifiPass();
  imgBuf = (uint8_t *)heap_caps_malloc(IMG_BUF_SIZE, MALLOC_CAP_SPIRAM);
  ffatOk = FFat.begin(false);  // photo storage, formatted on first upload
  if (ffatOk && !FFat.exists(PHOTO_DIR)) FFat.mkdir(PHOTO_DIR);
  scanPhotos();

  setStage(4);
  bleStart();
  if (digitalRead(PIN_LEFT) == LOW) {  // left held: forget iphone
    NimBLEDevice::deleteAllBonds();
    bonded = false;
  }
  if (BOOT_TEST) {
    testScreen(0x0030C0, 0xFFFFFF, "bluetooth ok", nullptr, nullptr, nullptr);
    delay(1200);
  }
  setStage(5);

  lastInput = millis();
  drawScreen();
  pushFrame();
  needRedraw = false;
}

void loop() {
  uint32_t now = millis();

  pollButtons(now);
  pollTouch(now);
  blePoll(now);
  uploadPoll(now);
  now = millis();

  if (screen != SCR_GALLERY && vidId) closeVideo();
  if (awake && screen == SCR_GALLERY && vidId && now - vidFrameAt >= 1000u / vidFps) needRedraw = true;  // next clip frame
  if (galOverlayUntil && (int32_t)(now - galOverlayUntil) >= 0) {
    galOverlayUntil = 0;
    if (screen == SCR_GALLERY) needRedraw = true;
  }

  if (now - lastClockRead >= 1000) {
    lastClockRead = now;
    clockTick();
  }

  if (awake && (screen == SCR_SDK_BOARD || screen == SCR_SDK_BOX)) sdkMs += now - lastGameTick;  // play time
  lastGameTick = now;

  if (awake) {
    uint32_t limit = (screen == SCR_NOTE) ? NOTE_SLEEP_MS : keepOnWake(screen) ? GAME_SLEEP_MS : SLEEP_AFTER_MS;
    if (now - lastInput > limit) {
      if (isGameScreen(screen) && sdkActive) sudokuSave();
      screenOff();
    } else if (needRedraw) {
      needRedraw = false;
      drawScreen();
      pushFrame();
    }
  }

  delay(uploadOn ? 2 : awake ? 10 : 30);
}
