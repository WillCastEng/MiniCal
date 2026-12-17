// ST7701 initialization, board pinout and bitmap text routines adapted from
// brycho11555/Waveshare-ESP32-S3-LCD-3.16-Hello-World (MIT).
// Panel timings and command sequences are based on the Waveshare board demo.

#include "Display.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include <algorithm>


// 3-Wire SPI pins (for ST7701 initialization)
#define LCD_CS  0   // Chip Select
#define LCD_SCL 2   // SPI Clock
#define LCD_SDA 1   // SPI Data
#define LCD_RST 16  // Reset

// RGB Parallel Interface Control Pins
#define LCD_DE    40  // Data Enable
#define LCD_VSYNC 39  // Vertical Sync
#define LCD_HSYNC 38  // Horizontal Sync
#define LCD_PCLK  41  // Pixel Clock

// RGB Data Pins - Red Channel (5 bits)
#define LCD_R0 17
#define LCD_R1 46
#define LCD_R2 3
#define LCD_R3 8
#define LCD_R4 18

// RGB Data Pins - Green Channel (6 bits)
#define LCD_G0 14
#define LCD_G1 13
#define LCD_G2 12
#define LCD_G3 11
#define LCD_G4 10
#define LCD_G5 9

// RGB Data Pins - Blue Channel (5 bits)
#define LCD_B0 21
#define LCD_B1 5
#define LCD_B2 45
#define LCD_B3 48
#define LCD_B4 47

// Backlight PWM Pin
#define LCD_BL 6  // Note: Inverted logic (0=bright, 255=off)

// ===========================================================================
// DISPLAY SPECIFICATIONS
// ===========================================================================

#define LCD_H_RES 320  // Horizontal resolution
#define LCD_V_RES 820  // Vertical resolution
#define LCD_PIXEL_CLOCK_HZ (16 * 1000 * 1000)

// ===========================================================================
// COLOR DEFINITIONS (RGB565 format)
// ===========================================================================
// GLOBAL VARIABLES
// ===========================================================================

esp_lcd_panel_handle_t panel_handle = NULL;  // RGB panel handle
uint16_t *frame_buffer = NULL;               // Pointer to frame buffer in PSRAM
static uint16_t* buffers[2]{};
static SemaphoreHandle_t verticalBlank = nullptr;
static unsigned drawingBuffer = 1;
static unsigned blanksToWait = 0;

static bool IRAM_ATTR signalVerticalBlank(esp_lcd_panel_handle_t,
                                          const esp_lcd_rgb_panel_event_data_t*, void*) {
  BaseType_t wake = pdFALSE;
  xSemaphoreGiveFromISR(verticalBlank, &wake);
  return wake == pdTRUE;
}

// ===========================================================================
// FONT DATA - 8x8 pixel font
// ===========================================================================
// Simple bitmap font for basic text rendering
// Each character is 8x8 pixels, stored as 8 bytes (one per row)

const uint8_t font8x8[][8] = {
  {0x3C, 0x42, 0x42, 0x42, 0x42, 0x42, 0x3C, 0x00}, // 0
  {0x10, 0x30, 0x10, 0x10, 0x10, 0x10, 0x38, 0x00}, // 1
  {0x3C, 0x42, 0x02, 0x0C, 0x30, 0x40, 0x7E, 0x00}, // 2
  {0x3C, 0x42, 0x02, 0x1C, 0x02, 0x42, 0x3C, 0x00}, // 3
  {0x08, 0x18, 0x28, 0x48, 0x7E, 0x08, 0x08, 0x00}, // 4
  {0x7E, 0x40, 0x7C, 0x02, 0x02, 0x42, 0x3C, 0x00}, // 5
  {0x1C, 0x20, 0x40, 0x7C, 0x42, 0x42, 0x3C, 0x00}, // 6
  {0x7E, 0x02, 0x04, 0x08, 0x10, 0x10, 0x10, 0x00}, // 7
  {0x3C, 0x42, 0x42, 0x3C, 0x42, 0x42, 0x3C, 0x00}, // 8
  {0x3C, 0x42, 0x42, 0x3E, 0x02, 0x04, 0x38, 0x00}, // 9
  {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, // space (index 10)
  {0x10, 0x28, 0x44, 0x44, 0x7C, 0x44, 0x44, 0x00}, // A (index 11)
  {0x78, 0x44, 0x44, 0x78, 0x44, 0x44, 0x78, 0x00}, // B
  {0x3C, 0x42, 0x40, 0x40, 0x40, 0x42, 0x3C, 0x00}, // C
  {0x78, 0x44, 0x42, 0x42, 0x42, 0x44, 0x78, 0x00}, // D
  {0x7E, 0x40, 0x40, 0x7C, 0x40, 0x40, 0x7E, 0x00}, // E
  {0x7E, 0x40, 0x40, 0x7C, 0x40, 0x40, 0x40, 0x00}, // F
  {0x3C, 0x42, 0x40, 0x4E, 0x42, 0x42, 0x3C, 0x00}, // G
  {0x42, 0x42, 0x42, 0x7E, 0x42, 0x42, 0x42, 0x00}, // H
  {0x38, 0x10, 0x10, 0x10, 0x10, 0x10, 0x38, 0x00}, // I
  {0x1C, 0x08, 0x08, 0x08, 0x08, 0x48, 0x30, 0x00}, // J
  {0x44, 0x48, 0x50, 0x60, 0x50, 0x48, 0x44, 0x00}, // K
  {0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x7E, 0x00}, // L
  {0x42, 0x66, 0x5A, 0x42, 0x42, 0x42, 0x42, 0x00}, // M
  {0x42, 0x62, 0x52, 0x4A, 0x46, 0x42, 0x42, 0x00}, // N
  {0x3C, 0x42, 0x42, 0x42, 0x42, 0x42, 0x3C, 0x00}, // O
  {0x7C, 0x42, 0x42, 0x7C, 0x40, 0x40, 0x40, 0x00}, // P
  {0x3C, 0x42, 0x42, 0x42, 0x4A, 0x44, 0x3A, 0x00}, // Q
  {0x7C, 0x42, 0x42, 0x7C, 0x48, 0x44, 0x42, 0x00}, // R
  {0x3C, 0x42, 0x40, 0x3C, 0x02, 0x42, 0x3C, 0x00}, // S
  {0x7F, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x00}, // T
  {0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x3C, 0x00}, // U
  {0x42, 0x42, 0x42, 0x42, 0x24, 0x24, 0x18, 0x00}, // V
  {0x42, 0x42, 0x42, 0x42, 0x5A, 0x66, 0x42, 0x00}, // W
  {0x42, 0x42, 0x24, 0x18, 0x24, 0x42, 0x42, 0x00}, // X
  {0x41, 0x22, 0x14, 0x08, 0x08, 0x08, 0x08, 0x00}, // Y
  {0x7E, 0x02, 0x04, 0x18, 0x20, 0x40, 0x7E, 0x00}, // Z
  {0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00}, // - (index 37)
  {0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00}, // . (index 38)
  {0x00, 0x18, 0x18, 0x00, 0x00, 0x18, 0x18, 0x00}, // : (index 39)
  {0x00, 0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00}, // ! (index 40)
  {0x02, 0x04, 0x08, 0x08, 0x10, 0x20, 0x40, 0x00}, // /
  {0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x10, 0x20}, // ,
  {0x18, 0x10, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00}, // '
  {0x0c, 0x10, 0x20, 0x20, 0x20, 0x10, 0x0c, 0x00}, // (
  {0x30, 0x08, 0x04, 0x04, 0x04, 0x08, 0x30, 0x00}, // )
  {0x30, 0x48, 0x48, 0x32, 0x4c, 0x44, 0x3a, 0x00}, // &
  {0, 0, 0x38, 0x04, 0x3c, 0x44, 0x3c, 0}, // a
  {0x40, 0x40, 0x58, 0x64, 0x44, 0x64, 0x58, 0}, // b
  {0, 0, 0x38, 0x44, 0x40, 0x44, 0x38, 0}, // c
  {0x04, 0x04, 0x34, 0x4c, 0x44, 0x4c, 0x34, 0}, // d
  {0, 0, 0x38, 0x44, 0x7c, 0x40, 0x38, 0}, // e
  {0x1c, 0x20, 0x78, 0x20, 0x20, 0x20, 0x20, 0}, // f
  {0, 0, 0x3c, 0x44, 0x44, 0x3c, 0x04, 0x38}, // g
  {0x40, 0x40, 0x58, 0x64, 0x44, 0x44, 0x44, 0}, // h
  {0x10, 0, 0x30, 0x10, 0x10, 0x10, 0x38, 0}, // i
  {0x08, 0, 0x18, 0x08, 0x08, 0x08, 0x48, 0x30}, // j
  {0x40, 0x40, 0x48, 0x50, 0x60, 0x50, 0x48, 0}, // k
  {0x30, 0x10, 0x10, 0x10, 0x10, 0x10, 0x38, 0}, // l
  {0, 0, 0x64, 0x5a, 0x52, 0x52, 0x52, 0}, // m
  {0, 0, 0x58, 0x64, 0x44, 0x44, 0x44, 0}, // n
  {0, 0, 0x38, 0x44, 0x44, 0x44, 0x38, 0}, // o
  {0, 0, 0x58, 0x64, 0x44, 0x78, 0x40, 0x40}, // p
  {0, 0, 0x34, 0x4c, 0x44, 0x3c, 0x04, 0x04}, // q
  {0, 0, 0x58, 0x64, 0x40, 0x40, 0x40, 0}, // r
  {0, 0, 0x3c, 0x40, 0x38, 0x04, 0x78, 0}, // s
  {0x20, 0x20, 0x78, 0x20, 0x20, 0x24, 0x18, 0}, // t
  {0, 0, 0x44, 0x44, 0x44, 0x4c, 0x34, 0}, // u
  {0, 0, 0x44, 0x44, 0x44, 0x28, 0x10, 0}, // v
  {0, 0, 0x42, 0x42, 0x52, 0x5a, 0x24, 0}, // w
  {0, 0, 0x44, 0x28, 0x10, 0x28, 0x44, 0}, // x
  {0, 0, 0x44, 0x44, 0x44, 0x3c, 0x04, 0x38}, // y
  {0, 0, 0x7c, 0x08, 0x10, 0x20, 0x7c, 0}, // z
};

// Convert ASCII character to font array index
int charToIndex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c == ' ') return 10;
  if (c >= 'A' && c <= 'Z') return c - 'A' + 11;
  if (c >= 'a' && c <= 'z') return c - 'a' + 47;
  if (c == '-') return 37;
  if (c == '.') return 38;
  if (c == ':') return 39;
  if (c == '!') return 40;
  if (c == '/') return 41;
  if (c == ',') return 42;
  if (c == '\'') return 43;
  if (c == '(') return 44;
  if (c == ')') return 45;
  if (c == '&') return 46;
  return 10; // default to space for unknown characters
}

// ===========================================================================
// BACKLIGHT CONTROL
// ===========================================================================

void initBacklight() {
  // Configure LEDC timer for PWM backlight control
  ledc_timer_config_t timer_conf = {
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .duty_resolution = LEDC_TIMER_8_BIT,  // 0-255 range
    .timer_num = LEDC_TIMER_3,
    .freq_hz = 50000,  // 50 kHz PWM frequency
    .clk_cfg = LEDC_AUTO_CLK
  };
  ESP_ERROR_CHECK(ledc_timer_config(&timer_conf));

  // Configure LEDC channel
  ledc_channel_config_t ledc_conf = {
    .gpio_num = LCD_BL,
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .channel = LEDC_CHANNEL_1,
    .intr_type = LEDC_INTR_DISABLE,
    .timer_sel = LEDC_TIMER_3,
    .duty = 0,  // Start at 0 = maximum brightness (inverted logic!)
    .hpoint = 0
  };
  ESP_ERROR_CHECK(ledc_channel_config(&ledc_conf));

  // Note: This display uses INVERTED backlight logic:
  // duty = 0   → Maximum brightness
  // duty = 255 → Display off
}

// ===========================================================================
// 3-WIRE SPI BIT-BANG FUNCTIONS (for ST7701 initialization)
// ===========================================================================

// Send command byte via 3-wire SPI
void spi_cmd(uint8_t cmd) {
  gpio_set_level((gpio_num_t)LCD_CS, 0);   // CS low (select)
  gpio_set_level((gpio_num_t)LCD_SDA, 0);  // First bit = 0 for command
  gpio_set_level((gpio_num_t)LCD_SCL, 0);
  delayMicroseconds(1);
  gpio_set_level((gpio_num_t)LCD_SCL, 1);
  delayMicroseconds(1);

  // Send 8 bits of command
  for (int i = 7; i >= 0; i--) {
    gpio_set_level((gpio_num_t)LCD_SDA, (cmd >> i) & 0x01);
    gpio_set_level((gpio_num_t)LCD_SCL, 0);
    delayMicroseconds(1);
    gpio_set_level((gpio_num_t)LCD_SCL, 1);
    delayMicroseconds(1);
  }
  gpio_set_level((gpio_num_t)LCD_CS, 1);  // CS high (deselect)
}

// Send data byte via 3-wire SPI
void spi_data(uint8_t data) {
  gpio_set_level((gpio_num_t)LCD_CS, 0);   // CS low (select)
  gpio_set_level((gpio_num_t)LCD_SDA, 1);  // First bit = 1 for data
  gpio_set_level((gpio_num_t)LCD_SCL, 0);
  delayMicroseconds(1);
  gpio_set_level((gpio_num_t)LCD_SCL, 1);
  delayMicroseconds(1);

  // Send 8 bits of data
  for (int i = 7; i >= 0; i--) {
    gpio_set_level((gpio_num_t)LCD_SDA, (data >> i) & 0x01);
    gpio_set_level((gpio_num_t)LCD_SCL, 0);
    delayMicroseconds(1);
    gpio_set_level((gpio_num_t)LCD_SCL, 1);
    delayMicroseconds(1);
  }
  gpio_set_level((gpio_num_t)LCD_CS, 1);  // CS high (deselect)
}

// Send command with data parameters
void st7701_send(uint8_t cmd, const uint8_t *data, uint8_t len) {
  spi_cmd(cmd);
  for (uint8_t i = 0; i < len; i++) {
    spi_data(data[i]);
  }
}

// ===========================================================================
// ST7701 INITIALIZATION
// ===========================================================================
// This sequence is from the official Waveshare LVGL V9 example
// It configures the ST7701 controller for RGB interface operation

void st7701_init() {
  // Hardware reset
  gpio_set_level((gpio_num_t)LCD_RST, 0);
  delay(10);
  gpio_set_level((gpio_num_t)LCD_RST, 1);
  delay(120);

  // Initialize ST7701 with complete command sequence
  // Each command configures different aspects of the display controller

  const uint8_t c1[] = {0x77, 0x01, 0x00, 0x00, 0x13};
  st7701_send(0xFF, c1, 5);  // Command page switch
  const uint8_t c2[] = {0x08};
  st7701_send(0xEF, c2, 1);
  const uint8_t c3[] = {0x77, 0x01, 0x00, 0x00, 0x10};
  st7701_send(0xFF, c3, 5);
  const uint8_t c4[] = {0xE5, 0x02};
  st7701_send(0xC0, c4, 2);  // Power control
  const uint8_t c5[] = {0x15, 0x0A};
  st7701_send(0xC1, c5, 2);
  const uint8_t c6[] = {0x07, 0x02};
  st7701_send(0xC2, c6, 2);
  const uint8_t c7[] = {0x10};
  st7701_send(0xCC, c7, 1);

  // Gamma curves (16 bytes each)
  const uint8_t b0[] = {0x00, 0x08, 0x51, 0x0D, 0xCE, 0x06, 0x00, 0x08, 0x08, 0x24, 0x05, 0xD0, 0x0F, 0x6F, 0x36, 0x1F};
  st7701_send(0xB0, b0, 16);
  const uint8_t b1[] = {0x00, 0x10, 0x4F, 0x0C, 0x11, 0x05, 0x00, 0x07, 0x07, 0x18, 0x02, 0xD3, 0x11, 0x6E, 0x34, 0x1F};
  st7701_send(0xB1, b1, 16);

  const uint8_t c8[] = {0x77, 0x01, 0x00, 0x00, 0x11};
  st7701_send(0xFF, c8, 5);
  const uint8_t b0_2[] = {0x4D};
  st7701_send(0xB0, b0_2, 1);
  const uint8_t b1_2[] = {0x37};
  st7701_send(0xB1, b1_2, 1);
  const uint8_t b2[] = {0x87};
  st7701_send(0xB2, b2, 1);
  const uint8_t b3[] = {0x80};
  st7701_send(0xB3, b3, 1);
  const uint8_t b5[] = {0x4A};
  st7701_send(0xB5, b5, 1);
  const uint8_t b7[] = {0x85};
  st7701_send(0xB7, b7, 1);
  const uint8_t b8[] = {0x21};
  st7701_send(0xB8, b8, 1);
  const uint8_t b9[] = {0x00, 0x13};
  st7701_send(0xB9, b9, 2);
  const uint8_t c0_2[] = {0x09};
  st7701_send(0xC0, c0_2, 1);
  const uint8_t c1_2[] = {0x78};
  st7701_send(0xC1, c1_2, 1);
  const uint8_t c2_2[] = {0x78};
  st7701_send(0xC2, c2_2, 1);
  const uint8_t d0[] = {0x88};
  st7701_send(0xD0, d0, 1);

  // Power on sequence
  const uint8_t e0[] = {0x80, 0x00, 0x02};
  st7701_send(0xE0, e0, 3);
  delay(100);

  // Display timing configuration
  const uint8_t e1[] = {0x0F, 0xA0, 0x00, 0x00, 0x10, 0xA0, 0x00, 0x00, 0x00, 0x60, 0x60};
  st7701_send(0xE1, e1, 11);
  const uint8_t e2[] = {0x30, 0x30, 0x60, 0x60, 0x45, 0xA0, 0x00, 0x00, 0x46, 0xA0, 0x00, 0x00, 0x00};
  st7701_send(0xE2, e2, 13);
  const uint8_t e3[] = {0x00, 0x00, 0x33, 0x33};
  st7701_send(0xE3, e3, 4);
  const uint8_t e4[] = {0x44, 0x44};
  st7701_send(0xE4, e4, 2);
  const uint8_t e5[] = {0x0F, 0x4A, 0xA0, 0xA0, 0x11, 0x4A, 0xA0, 0xA0, 0x13, 0x4A, 0xA0, 0xA0, 0x15, 0x4A, 0xA0, 0xA0};
  st7701_send(0xE5, e5, 16);
  const uint8_t e6[] = {0x00, 0x00, 0x33, 0x33};
  st7701_send(0xE6, e6, 4);
  const uint8_t e7[] = {0x44, 0x44};
  st7701_send(0xE7, e7, 2);
  const uint8_t e8[] = {0x10, 0x4A, 0xA0, 0xA0, 0x12, 0x4A, 0xA0, 0xA0, 0x14, 0x4A, 0xA0, 0xA0, 0x16, 0x4A, 0xA0, 0xA0};
  st7701_send(0xE8, e8, 16);
  const uint8_t eb[] = {0x02, 0x00, 0x4E, 0x4E, 0xEE, 0x44, 0x00};
  st7701_send(0xEB, eb, 7);
  const uint8_t ed[] = {0xFF, 0xFF, 0x04, 0x56, 0x72, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x27, 0x65, 0x40, 0xFF, 0xFF};
  st7701_send(0xED, ed, 16);
  const uint8_t ef[] = {0x08, 0x08, 0x08, 0x40, 0x3F, 0x64};
  st7701_send(0xEF, ef, 6);

  const uint8_t c9[] = {0x77, 0x01, 0x00, 0x00, 0x13};
  st7701_send(0xFF, c9, 5);
  const uint8_t e8_2[] = {0x00, 0x0E};
  st7701_send(0xE8, e8_2, 2);
  const uint8_t c10[] = {0x77, 0x01, 0x00, 0x00, 0x00};
  st7701_send(0xFF, c10, 5);

  // Exit sleep mode
  spi_cmd(0x11);
  delay(120);

  const uint8_t c11[] = {0x77, 0x01, 0x00, 0x00, 0x13};
  st7701_send(0xFF, c11, 5);
  const uint8_t e8_3[] = {0x00, 0x0C};
  st7701_send(0xE8, e8_3, 2);
  delay(10);
  const uint8_t e8_4[] = {0x00, 0x00};
  st7701_send(0xE8, e8_4, 2);
  const uint8_t c12[] = {0x77, 0x01, 0x00, 0x00, 0x00};
  st7701_send(0xFF, c12, 5);

  // Set pixel format to RGB565
  const uint8_t pixfmt[] = {0x55};
  st7701_send(0x3A, pixfmt, 1);

  // Set memory access control (orientation)
  const uint8_t madctl[] = {0x00};
  st7701_send(0x36, madctl, 1);

  // Enable tearing effect (vsync output)
  const uint8_t te[] = {0x00};
  st7701_send(0x35, te, 1);

  // Display on
  spi_cmd(0x29);
  delay(20);
}

// ===========================================================================
// RGB PANEL INITIALIZATION
// ===========================================================================

void rgb_panel_init() {
  // Configure ESP32 RGB LCD peripheral
  esp_lcd_rgb_panel_config_t panel_config = {};
  panel_config.clk_src = LCD_CLK_SRC_DEFAULT;

  // Timing parameters (from Waveshare official example)
  panel_config.timings.pclk_hz = LCD_PIXEL_CLOCK_HZ;
  panel_config.timings.h_res = LCD_H_RES;
  panel_config.timings.v_res = LCD_V_RES;
  panel_config.timings.hsync_pulse_width = 6;
  panel_config.timings.hsync_back_porch = 30;
  panel_config.timings.hsync_front_porch = 30;
  panel_config.timings.vsync_pulse_width = 40;
  panel_config.timings.vsync_back_porch = 20;
  panel_config.timings.vsync_front_porch = 20;
  panel_config.timings.flags.pclk_active_neg = true;  // Pixel clock polarity

  // Data format
  panel_config.data_width = 16;  // RGB565 = 16 bits per pixel
  panel_config.bits_per_pixel = 16;

  // Frame buffer configuration
  panel_config.num_fbs = 2;
  // Stage scanlines in internal RAM so PSRAM contention cannot starve the LCD FIFO.
  panel_config.bounce_buffer_size_px = 10 * LCD_H_RES;
  panel_config.sram_trans_align = 0;
  panel_config.psram_trans_align = 64;

  // Control signal pins
  panel_config.hsync_gpio_num = LCD_HSYNC;
  panel_config.vsync_gpio_num = LCD_VSYNC;
  panel_config.de_gpio_num = LCD_DE;
  panel_config.pclk_gpio_num = LCD_PCLK;
  panel_config.disp_gpio_num = -1;  // Not used

  // Data pins - CRITICAL: Must be in B-G-R order!
  // This is different from typical R-G-B order!
  panel_config.data_gpio_nums[0] = LCD_B0;   // Blue channel first
  panel_config.data_gpio_nums[1] = LCD_B1;
  panel_config.data_gpio_nums[2] = LCD_B2;
  panel_config.data_gpio_nums[3] = LCD_B3;
  panel_config.data_gpio_nums[4] = LCD_B4;
  panel_config.data_gpio_nums[5] = LCD_G0;   // Green channel second
  panel_config.data_gpio_nums[6] = LCD_G1;
  panel_config.data_gpio_nums[7] = LCD_G2;
  panel_config.data_gpio_nums[8] = LCD_G3;
  panel_config.data_gpio_nums[9] = LCD_G4;
  panel_config.data_gpio_nums[10] = LCD_G5;
  panel_config.data_gpio_nums[11] = LCD_R0;  // Red channel last
  panel_config.data_gpio_nums[12] = LCD_R1;
  panel_config.data_gpio_nums[13] = LCD_R2;
  panel_config.data_gpio_nums[14] = LCD_R3;
  panel_config.data_gpio_nums[15] = LCD_R4;

  // Use PSRAM for frame buffer (required for this resolution!)
  panel_config.flags.fb_in_psram = true;

  // Create RGB panel
  ESP_ERROR_CHECK(esp_lcd_new_rgb_panel(&panel_config, &panel_handle));
  ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
  void* front = nullptr;
  void* back = nullptr;
  ESP_ERROR_CHECK(esp_lcd_rgb_panel_get_frame_buffer(panel_handle, 2, &front, &back));
  buffers[0] = static_cast<uint16_t*>(front);
  buffers[1] = static_cast<uint16_t*>(back);
  verticalBlank = xSemaphoreCreateCounting(2, 0);
  configASSERT(verticalBlank);
  esp_lcd_rgb_panel_event_callbacks_t callbacks = {};
  callbacks.on_vsync = signalVerticalBlank;
  ESP_ERROR_CHECK(esp_lcd_rgb_panel_register_event_callbacks(panel_handle, &callbacks, nullptr));
  ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));
}

// ===========================================================================
// DRAWING FUNCTIONS
// ===========================================================================

// Fill entire screen with a single color
void fillScreen(uint16_t color) {
  for (int i = 0; i < LCD_H_RES * LCD_V_RES; i++) {
    frame_buffer[i] = color;
  }
}

// Draw a single pixel
void drawPixel(int x, int y, uint16_t color) {
  if (x >= 0 && x < LCD_V_RES && y >= 0 && y < LCD_H_RES) {
    frame_buffer[x * LCD_H_RES + (LCD_H_RES - 1 - y)] = color;
  }
}

// Draw a character from the 8x8 font
void drawChar(int x, int y, char c, uint16_t color, uint16_t bg, int scale) {
  int idx = charToIndex(c);
  for (int row = 0; row < 8; row++) {
    uint8_t line = font8x8[idx][row];
    for (int col = 0; col < 8; col++) {
      bool pixel = line & (1 << (7 - col));
      // Draw scaled pixel
      for (int sy = 0; sy < scale; sy++) {
        for (int sx = 0; sx < scale; sx++) {
          drawPixel(x + col * scale + sx, y + row * scale + sy, pixel ? color : bg);
        }
      }
    }
  }
}

// Draw a text string
void drawText(int x, int y, const char* text, uint16_t color, uint16_t bg, int scale) {
  int cursorX = x;
  while (*text) {
    drawChar(cursorX, y, *text, color, bg, scale);
    cursorX += 8 * scale;  // Move cursor by scaled character width
    text++;
  }
}

// ===========================================================================

bool beginDisplay() {
  if (!psramFound()) return false;
  gpio_set_direction((gpio_num_t)LCD_RST, GPIO_MODE_OUTPUT);
  gpio_set_direction((gpio_num_t)LCD_CS, GPIO_MODE_OUTPUT);
  gpio_set_direction((gpio_num_t)LCD_SDA, GPIO_MODE_OUTPUT);
  gpio_set_direction((gpio_num_t)LCD_SCL, GPIO_MODE_OUTPUT);
  gpio_set_level((gpio_num_t)LCD_CS, 1);
  gpio_set_level((gpio_num_t)LCD_SCL, 1);
  st7701_init();
  rgb_panel_init();
  initBacklight();
  ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 55);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
  return true;
}

bool beginFrame() {
  while (blanksToWait) {
    if (xSemaphoreTake(verticalBlank, 0) != pdTRUE) return false;
    --blanksToWait;
  }
  frame_buffer = buffers[drawingBuffer];
  return true;
}

void setScreenAwake(bool awake) {
  ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, awake ? 55 : 255);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
}

void presentFrame() {
  if (esp_lcd_panel_draw_bitmap(panel_handle, 0, 0, LCD_H_RES, LCD_V_RES, frame_buffer) != ESP_OK) return;
  // Wait through a full scanned frame before using the old front buffer again.
  while (xSemaphoreTake(verticalBlank, 0) == pdTRUE) {}
  blanksToWait = 2;
  drawingBuffer ^= 1;
}

void box(int x, int y, int width, int height, uint16_t color) {
  const int left = std::max(0, x);
  const int right = std::min(LCD_V_RES, x + width);
  const int top = std::max(0, y);
  const int bottom = std::min(LCD_H_RES, y + height);
  if (left >= right || top >= bottom) return;
  for (int column = left; column < right; ++column) {
    uint16_t* row = frame_buffer + column * LCD_H_RES;
    std::fill(row + LCD_H_RES - bottom, row + LCD_H_RES - top, color);
  }
}
