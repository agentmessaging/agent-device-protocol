// Both eyes on the 640x172 screen of a Waveshare ESP32-S3-Touch-LCD-3.49, version 2 (Rev1.1 on the board; every unit
// shipped since June 2026). Version 1 has other backlight and reset pins and stays dark with this file.
// Screen: AXS15231B on QSPI, 172 x 640 upright, so its rows are the face's columns. Backlight: GPIO42 (low is bright)
// and the enable on pin 1 of the TCA9554 I/O expander, which also holds the screen's reset (pin 5) and the board's own
// power when it runs from its battery (pin 6), and switches the speaker's amplifier (pin 7).
#include "face.h"
#include "face_sign.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_axs15231b.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define PIN_CS 9
#define PIN_SCLK 10
#define PIN_D0 11
#define PIN_D1 12
#define PIN_D2 13
#define PIN_D3 14
#define PIN_BACKLIGHT 42
#define PIN_SDA 47
#define PIN_SCL 48
#define EXPANDER 0x20
#define EX_BACKLIGHT (1 << 1)
#define EX_RESET (1 << 5)
#define EX_POWER (1 << 6)
#define EX_SOUND (1 << 7)
#define W 640
#define H 172
#define APART 386  // between the eyes' centres: 55% of the way from 240 to the screen's edges (owner, 2026-12-23)
#define STRIP 32  // columns of the face per transfer
#define FRAME_MS 33

static const char *TAG = "face";
volatile int face_lost;
const int face_left = 0;
static esp_lcd_panel_handle_t panel;
static i2c_master_dev_handle_t expander;
static SemaphoreHandle_t done;
static uint16_t *buf[2];
static int which;

static bool sent(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *d, void *ctx) {
  BaseType_t woke = pdFALSE;
  xSemaphoreGiveFromISR(done, &woke);
  return woke == pdTRUE;
}

static void wait_sent(void) {
  if (!xSemaphoreTake(done, pdMS_TO_TICKS(500))) face_lost++;
}

static esp_err_t expander_write(uint8_t reg, uint8_t value) {
  return i2c_master_transmit(expander, (uint8_t[]){reg, value}, 2, 100);
}

static void outputs(uint8_t on) {
  esp_err_t err = expander_write(1, on);  // the output register
  if (err) ESP_LOGE(TAG, "I/O expander: %s", esp_err_to_name(err));
}

void face_init(void) {
  gpio_config_t light = {.pin_bit_mask = 1ULL << PIN_BACKLIGHT, .mode = GPIO_MODE_OUTPUT};
  gpio_config(&light);
  gpio_set_level(PIN_BACKLIGHT, 0);  // full brightness once the expander enables it
  i2c_master_bus_handle_t bus;
  i2c_master_bus_config_t bc = {.i2c_port = I2C_NUM_0, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL,
                                .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true};
  ESP_ERROR_CHECK(i2c_new_master_bus(&bc, &bus));
  i2c_device_config_t dc = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = EXPANDER, .scl_speed_hz = 100000};
  ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dc, &expander));
  // The levels first, then the pins become outputs (0 in the direction register), so nothing glitches
  outputs(EX_POWER | EX_RESET);
  expander_write(3, (uint8_t)~(EX_POWER | EX_RESET | EX_BACKLIGHT | EX_SOUND));
  vTaskDelay(pdMS_TO_TICKS(30));
  outputs(EX_POWER);
  vTaskDelay(pdMS_TO_TICKS(250));
  outputs(EX_POWER | EX_RESET);
  vTaskDelay(pdMS_TO_TICKS(150));

  done = xSemaphoreCreateCounting(2, 2);
  spi_bus_config_t sc = {.sclk_io_num = PIN_SCLK, .data0_io_num = PIN_D0, .data1_io_num = PIN_D1, .data2_io_num = PIN_D2,
                         .data3_io_num = PIN_D3, .max_transfer_sz = STRIP * H * 2};
  ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &sc, SPI_DMA_CH_AUTO));
  esp_lcd_panel_io_handle_t io;
  esp_lcd_panel_io_spi_config_t ic = AXS15231B_PANEL_IO_QSPI_CONFIG(PIN_CS, sent, NULL);
  ic.trans_queue_depth = 2;
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI3_HOST, &ic, &io));
  // The panel keeps its own settings: only wake it and turn it on
  static const axs15231b_lcd_init_cmd_t start[] = {{0x11, NULL, 0, 100}, {0x29, NULL, 0, 100}};
  axs15231b_vendor_config_t vc = {.init_cmds = start, .init_cmds_size = 2, .flags.use_qspi_interface = 1};
  esp_lcd_panel_dev_config_t pc = {.reset_gpio_num = -1, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB, .bits_per_pixel = 16,
                                   .vendor_config = &vc};
  ESP_ERROR_CHECK(esp_lcd_new_panel_axs15231b(io, &pc, &panel));
  ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
  for (int i = 0; i < 2; i++) buf[i] = heap_caps_malloc(STRIP * H * 2, MALLOC_CAP_DMA);
  assert(buf[0] && buf[1]);
  face_fill(0);
  outputs(EX_POWER | EX_RESET | EX_BACKLIGHT | EX_SOUND);  // lit once the screen is clean
}

void face_refresh(void) {}  // screen and board share one supply: nothing resets one without the other

// On QSPI the panel takes no row address: a frame is always sent whole, from its first row
void face_fill(uint16_t color) {
  for (int x = 0; x < W; x += STRIP) {
    wait_sent();
    for (int k = 0; k < STRIP * H; k++) buf[which][k] = color;
    esp_lcd_panel_draw_bitmap(panel, 0, x, H, x + STRIP, buf[which]);
    which ^= 1;
  }
}

static volatile int sign, sign_shown;
void face_sign(int level) { sign = level; }
int face_sign_shown(void) { return sign_shown; }

// A dot at the top between the eyes, with a black edge so it shows on a picture too
static void draw_sign(int level, int x0, bool flip, uint16_t *out) {
  const int r = level == 2 ? 9 : 5, edge = r + 3;
  const uint16_t color = level == 2 ? eye_rgb(255, 0, 0) : eye_rgb(150, 80, 0);
  for (int dx = -edge; dx <= edge; dx++)
    for (int dy = -edge; dy <= edge; dy++) {
      int d = dx * dx + dy * dy, x = W / 2 + dx - x0, up = flip ? 14 + dy : H - 1 - (14 + dy);
      if (x >= 0 && x < STRIP && d <= edge * edge) out[x * H + up] = d <= r * r ? color : 0;
    }
}

void face_draw(const eye_look_t e[2]) {
#if CONFIG_ADP_FACE_FLIP
  const bool flip = true;
#else
  const bool flip = false;
#endif
  static TickType_t last;
  if (!xTaskDelayUntil(&last, pdMS_TO_TICKS(FRAME_MS))) {  // a slow frame: leave the idle task its turn, and do not race
    vTaskDelay(1);
    last = xTaskGetTickCount();
  }
  const int level = sign;
  for (int x = 0; x < W; x += STRIP) {
    wait_sent();
    eye_draw_wide(&e[face_left], &e[!face_left], W, H, APART, x, STRIP, flip, buf[which]);
    if (level) draw_sign(level, x, flip, buf[which]);
    esp_lcd_panel_draw_bitmap(panel, 0, x, H, x + STRIP, buf[which]);
    which ^= 1;
  }
  sign_shown = level;
}
