// digicharm hardware test: screen + touch + 3 buttons (+ boot button)
// board settings: ESP32S3 Dev Module, Flash 16MB, USB CDC On Boot "Enabled"
//

#include <LovyanGFX.hpp>

#define PIN_QSPI_CS   9
#define PIN_QSPI_CLK  10
#define PIN_QSPI_D0   11
#define PIN_QSPI_D1   12
#define PIN_QSPI_D2   13
#define PIN_QSPI_D3   14
#define PIN_LCD_RST   21
#define PIN_LCD_EN    42
#define PIN_TP_SDA    47
#define PIN_TP_SCL    48

class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_CO5300 _panel;
  lgfx::Bus_SPI      _bus;
  lgfx::Touch_FT5x06 _touch;
public:
  LGFX() {
    { auto c = _bus.config();
      c.spi_host = SPI2_HOST; c.spi_mode = 0; c.freq_write = 40000000; c.freq_read = 16000000;
      c.spi_3wire = true; c.use_lock = true; c.dma_channel = SPI_DMA_CH_AUTO;
      c.pin_sclk = PIN_QSPI_CLK; c.pin_io0 = PIN_QSPI_D0; c.pin_io1 = PIN_QSPI_D1;
      c.pin_io2 = PIN_QSPI_D2; c.pin_io3 = PIN_QSPI_D3; c.pin_dc = -1;
      _bus.config(c); _panel.setBus(&_bus); }
    { auto c = _panel.config();
      c.pin_cs = PIN_QSPI_CS; c.pin_rst = PIN_LCD_RST; c.pin_busy = -1;
      c.panel_width = 466; c.panel_height = 466; c.memory_width = 466; c.memory_height = 466;
      c.offset_x = 6; c.offset_y = 0; c.offset_rotation = 0;
      c.readable = false; c.invert = false; c.rgb_order = false; c.dlen_16bit = false; c.bus_shared = false;
      _panel.config(c); }
    { auto c = _touch.config();
      c.x_min = 0; c.x_max = 465; c.y_min = 0; c.y_max = 465;
      c.pin_int = -1; c.bus_shared = false; c.offset_rotation = 0;
      c.i2c_port = 0; c.i2c_addr = 0x38; c.pin_sda = PIN_TP_SDA; c.pin_scl = PIN_TP_SCL; c.freq = 400000;
      _touch.config(c); _panel.setTouch(&_touch); }
    setPanel(&_panel);
  }
};
LGFX lcd;

// this version only uses full-screen colors, because full-screen fills are the one thing
// we've confirmed this screen shows.
//
// what you should see
//   red -> green -> blue   (startup)
//   dark grey               = running, nothing pressed
//   pink                    = LEFT button held   (gpio1)
//   mint                    = MID button held    (gpio2)
//   lavender                = RIGHT button held  (gpio3)
//   white                   = BOOT button held   (gpio0, on the module)
//   yellow                  = touching the screen (only if USE_TOUCH is 1)
// if red/green/blue keeps repeating by itself, the board is crashing and restarting.

#define USE_TOUCH 1   // leave 0 for the first test, then try 1

struct Btn { int pin; uint32_t color; const char* name; };
Btn btns[] = {
  {1, 0xFF8FB8, "LEFT (gpio1)"},
  {2, 0x7FE0C0, "MID (gpio2)"},
  {3, 0xB9A6FF, "RIGHT (gpio3)"},
  {0, 0xFFFFFF, "BOOT (gpio0)"},
};
const uint32_t IDLE_COLOR = 0x303030;
uint32_t shown = 1;   // force first draw

void show(uint32_t c) { if (c != shown) { lcd.fillScreen(c); shown = c; } }

void setup() {
  Serial.begin(115200);
  pinMode(PIN_LCD_EN, OUTPUT); digitalWrite(PIN_LCD_EN, HIGH); delay(20);
  for (auto &b : btns) pinMode(b.pin, INPUT_PULLUP);
  lcd.init();
  lcd.setBrightness(200);
  const uint32_t rgb[] = {0xFF0000, 0x00FF00, 0x0000FF};
  for (auto c : rgb) { lcd.fillScreen(c); delay(500); }

  // shape test: partial areas (this is what the cat needs)
  lcd.fillScreen(0x000000);
  lcd.fillRect(0, 0, 234, 466, 0xFF0000);     // A: left half red
  delay(2500);
  lcd.fillScreen(0x000000);
  lcd.fillRect(0, 0, 466, 234, 0x00FF00);     // B: top half green
  delay(2500);
  lcd.fillScreen(0x000000);
  lcd.fillRect(134, 134, 198, 198, 0x0000FF); // C: blue square in the middle
  delay(2500);
  Serial.println("[test] running");
}

void loop() {
  uint32_t c = IDLE_COLOR;
  for (auto &b : btns) if (digitalRead(b.pin) == LOW) { c = b.color; Serial.printf("[test] %s\n", b.name); break; }
#if USE_TOUCH
  int32_t x, y;
  if (c == IDLE_COLOR && lcd.getTouch(&x, &y)) c = 0xFFE066;
#endif
  show(c);
  delay(20);
}
