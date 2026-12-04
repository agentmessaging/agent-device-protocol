// Eyes for an ADP board (clients/embedded/esp32 with ADP_EYES): two GC9A01 240x240 round displays on one SPI
// bus, following the "EYES <state>" lines the main board sends on the link. Seeed XIAO ESP32-C5 pins:
// SCL D8 (GPIO8), SDA D10 (GPIO10), DC D2 (GPIO25), RST D3 (GPIO7), CS D0 (GPIO1) left and D1 (GPIO0) right,
// link RX D7 (GPIO12). States: idle, hear, think, talk, sleep, setup. No line for 6 s: sleep.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "draw.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_lcd_gc9a01.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define PIN_SCLK 8
#define PIN_MOSI 10
#define PIN_DC 25
#define PIN_RST 7
#define PIN_CS_LEFT 1
#define PIN_CS_RIGHT 0
#define PIN_LINK_RX 12
#define BAND 24  // rows per transfer
// On the toy the displays' pins face the C5: the left eye's header points right, the right eye's left
static const eye_mount_t MOUNT[2] = {EYE_HEADER_RIGHT, EYE_HEADER_LEFT};
#define SPI_HZ (20 * 1000 * 1000)  // jumper wires: 40 MHz can garble the picture

static const char *TAG = "eyes";
static esp_lcd_panel_handle_t panel[2];
static SemaphoreHandle_t done;
static volatile int state;  // index into STATES
static volatile int64_t heard_at;
static const char *STATES[] = {"idle", "hear", "think", "talk", "sleep", "setup"};
enum { IDLE, HEAR, THINK, TALK, SLEEP, SETUP };

static bool sent(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *d, void *ctx) {
  BaseType_t woke = pdFALSE;
  xSemaphoreGiveFromISR(done, &woke);
  return woke == pdTRUE;
}

// Set up both displays again: a power dip (the main board starting Wi-Fi on the same USB cable) resets a display,
// which then shows random pixels until it is set up again
static volatile int frames, lost;

// A transfer's "done" can be lost (a supply dip on the bus): wait at most 500 ms, so the eyes miss a frame
// instead of freezing on the last picture forever
static void wait_sent(void) {
  if (!xSemaphoreTake(done, pdMS_TO_TICKS(500))) lost++;
}

static void displays_setup(void) {
  gpio_set_level(PIN_RST, 0);
  vTaskDelay(pdMS_TO_TICKS(20));
  gpio_set_level(PIN_RST, 1);
  vTaskDelay(pdMS_TO_TICKS(150));
  for (int i = 0; i < 2; i++) {
    esp_lcd_panel_init(panel[i]);
    esp_lcd_panel_invert_color(panel[i], true);
    esp_lcd_panel_disp_on_off(panel[i], true);
  }
}

static void displays_init(void) {
  done = xSemaphoreCreateCounting(2, 2);
  spi_bus_config_t bus = {.sclk_io_num = PIN_SCLK, .mosi_io_num = PIN_MOSI, .miso_io_num = -1, .quadwp_io_num = -1,
                          .quadhd_io_num = -1, .max_transfer_sz = 64};
  // shortcut: no DMA (XIAO C5: DMA transfers never reached the displays), 64-byte transfers; find the DMA fault to speed up
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_DISABLED));
  // One reset line for both displays
  gpio_config_t rst = {.pin_bit_mask = 1ULL << PIN_RST, .mode = GPIO_MODE_OUTPUT};
  gpio_config(&rst);
  gpio_set_level(PIN_RST, 0);
  vTaskDelay(pdMS_TO_TICKS(20));
  gpio_set_level(PIN_RST, 1);
  vTaskDelay(pdMS_TO_TICKS(150));
  const int cs[2] = {PIN_CS_LEFT, PIN_CS_RIGHT};
  for (int i = 0; i < 2; i++) {
    esp_lcd_panel_io_handle_t io;
    vTaskDelay(pdMS_TO_TICKS(i ? 0 : 300));  // let the shared 5 V settle after power-on
    esp_lcd_panel_io_spi_config_t ioc = GC9A01_PANEL_IO_SPI_CONFIG(cs[i], PIN_DC, sent, NULL);
    ioc.pclk_hz = SPI_HZ;
    ioc.trans_queue_depth = 2;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &ioc, &io));
    esp_lcd_panel_dev_config_t pc = {.reset_gpio_num = -1, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR, .bits_per_pixel = 16};
    ESP_ERROR_CHECK(esp_lcd_new_panel_gc9a01(io, &pc, &panel[i]));
    esp_lcd_panel_init(panel[i]);
    esp_lcd_panel_invert_color(panel[i], true);  // IPS panels; if red shows as blue, flip rgb_ele_order instead
    esp_lcd_panel_disp_on_off(panel[i], true);
  }
}

// The link: "EYES <state>" lines; anything else (the main board's boot text) is ignored
static void link_task(void *arg) {
  uart_config_t c = {.baud_rate = 115200, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                     .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
  esp_err_t err = uart_driver_install(UART_NUM_1, 512, 0, 0, NULL, 0);
  if (!err) err = uart_param_config(UART_NUM_1, &c);
  if (!err) err = uart_set_pin(UART_NUM_1, UART_PIN_NO_CHANGE, PIN_LINK_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  if (err) ESP_LOGE(TAG, "link on GPIO%d did not start: %s", PIN_LINK_RX, esp_err_to_name(err));
  char line[32];
  int n = 0, bytes = 0, lines = 0, other = 0;
  int64_t told = esp_timer_get_time();
  for (;;) {
    uint8_t ch;
    if (esp_timer_get_time() - told > 5000000) {  // what the link carried in the last 5 s
      ESP_LOGI(TAG, "link: %d bytes, %d EYES lines, %d other lines, pin level %d; %d frames, %d lost transfers", bytes, lines, other, gpio_get_level(PIN_LINK_RX), frames, lost);
      bytes = lines = other = 0;
      told = esp_timer_get_time();
    }
    if (uart_read_bytes(UART_NUM_1, &ch, 1, pdMS_TO_TICKS(1000)) != 1) continue;
    bytes++;
    if (ch != '\n') {
      if (n < (int)sizeof line - 1) line[n++] = (char)ch;
      continue;
    }
    line[n] = 0;
    n = 0;
    if (strncmp(line, "EYES ", 5)) {
      if (other++ < 2) ESP_LOGI(TAG, "link: not an EYES line: %.24s", line);
      continue;
    }
    lines++;
    for (int i = 0; i < 6; i++)
      if (!strcmp(line + 5, STATES[i])) {
        if (state != i) ESP_LOGI(TAG, "%s", STATES[i]);
        state = i;
        heard_at = esp_timer_get_time();
      }
  }
}

static float approach(float v, float to, float k) { return v + (to - v) * k; }
static float rnd(float a, float b) { return a + (b - a) * (esp_random() % 1000) / 1000.0f; }

void app_main(void) {
  displays_init();
  xTaskCreate(link_task, "link", 3072, NULL, 5, NULL);
  uint16_t *buf[2] = {heap_caps_malloc(EYE_W * BAND * 2, MALLOC_CAP_DMA), heap_caps_malloc(EYE_W * BAND * 2, MALLOC_CAP_DMA)};
  eye_look_t e = {.open = 1, .iris = 80, .pupil = 34, .color = eye_rgb(0, 200, 255)};
  float tx = 0, ty = 0;
  int64_t next_look = 0, next_blink = 0, blink_end = 0;
  int which = 0;
  // A restart that was not a power-on (a brownout, a crash): one magenta screen, so it shows without a computer
  esp_reset_reason_t why = esp_reset_reason();
  if (why != ESP_RST_POWERON && why != ESP_RST_USB && why != ESP_RST_SW) {
    ESP_LOGW(TAG, "restarted, reason %d", why);
    for (int i = 0; i < 2; i++)
      for (int y = 0; y < EYE_H; y += BAND) {
        wait_sent();
        for (int k = 0; k < EYE_W * BAND; k++) buf[which][k] = eye_rgb(255, 0, 255);
        esp_lcd_panel_draw_bitmap(panel[i], 0, y, EYE_W, y + BAND, buf[which]);
        which ^= 1;
      }
    vTaskDelay(pdMS_TO_TICKS(1500));
  }
  // Start-up check: each eye red, green, blue, so a display that shows nothing is a wiring fault, not the picture
  const uint16_t test[3] = {eye_rgb(255, 0, 0), eye_rgb(0, 255, 0), eye_rgb(0, 0, 255)};
  for (int t = 0; t < 3; t++) {
    for (int i = 0; i < 2; i++)
      for (int y = 0; y < EYE_H; y += BAND) {
        wait_sent();
        for (int k = 0; k < EYE_W * BAND; k++) buf[which][k] = test[t];
        esp_lcd_panel_draw_bitmap(panel[i], 0, y, EYE_W, y + BAND, buf[which]);
        which ^= 1;
      }
    ESP_LOGI(TAG, "test colour %d drawn", t);
    vTaskDelay(pdMS_TO_TICKS(700));
  }
  heard_at = esp_timer_get_time();  // awake for a few seconds before the link decides
  int64_t setup_at = esp_timer_get_time();
  for (;;) {
    if (esp_timer_get_time() - setup_at > 5000000) {  // every 5 s, between frames
      for (int k = 0; k < 2; k++) wait_sent();  // both buffers' transfers finished
      displays_setup();
      xSemaphoreGive(done);
      xSemaphoreGive(done);
      setup_at = esp_timer_get_time();
    }
    int64_t now = esp_timer_get_time();
    int s = state;
    if (s != SLEEP && now - heard_at > 6000000) s = SLEEP;  // the main board is off or the link is down
    float t = now / 1e6f, open = 1, iris = 80, pupil = 34;
    int r = 0, g = 200, b = 255;
    switch (s) {
      case HEAR: iris = 92; pupil = 44; r = 40; g = 255; b = 140; tx = 0; ty = 0; break;  // wide, looking at you
      case THINK: iris = 76; pupil = 26; r = 170; g = 90; b = 255; tx = 0.7f; ty = -0.7f; break;
      case TALK: pupil = 32 + 8 * sinf(t * 9); r = 255; g = 190; b = 40; tx = 0; ty = 0.1f; break;
      case SLEEP: open = 0.03f; r = 60; g = 120; b = 220; break;  // closed: a thin line
      case SETUP: r = 255; g = 140; b = 0; open = fmodf(t, 1.4f) < 0.7f ? 1 : 0.15f; break;
      default:  // idle: look around now and then
        if (now > next_look) {
          tx = rnd(-0.8f, 0.8f);
          ty = rnd(-0.5f, 0.5f);
          next_look = now + (int64_t)(rnd(1.2f, 4.0f) * 1e6f);
        }
    }
    if (s != SLEEP && s != SETUP) {
      if (now > next_blink) {
        blink_end = now + 140000;
        next_blink = now + (int64_t)(rnd(2.5f, 6.0f) * 1e6f);
      }
      if (now < blink_end) open = 0.05f;
    }
    e.look_x = approach(e.look_x, tx, 0.25f);
    e.look_y = approach(e.look_y, ty, 0.25f);
    e.open = approach(e.open, open, 0.5f);
    e.iris = approach(e.iris, iris, 0.2f);
    e.pupil = approach(e.pupil, pupil, 0.3f);
    e.color = eye_rgb(r, g, b);
    for (int i = 0; i < 2; i++)
      for (int y = 0; y < EYE_H; y += BAND) {
        wait_sent();  // this buffer's last transfer has finished
        eye_draw_rows(&e, MOUNT[i], y, BAND, buf[which]);
        esp_lcd_panel_draw_bitmap(panel[i], 0, y, EYE_W, y + BAND, buf[which]);
        which ^= 1;
      }
    frames++;
  }
}
