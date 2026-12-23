// The toy's screens: two GC9A01 240x240 round displays on one SPI bus. Seeed XIAO ESP32-C5 pins: SCL D8 (GPIO8),
// SDA D10 (GPIO10), DC D2 (GPIO25), RST D3 (GPIO7), CS D0 (GPIO1) left and D1 (GPIO0) right.
#include "face.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_gc9a01.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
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
#define BAND 24  // rows per transfer
// On the toy the displays' pins face the C5: the left eye's header points right, the right eye's left
static const eye_mount_t MOUNT[2] = {EYE_HEADER_LEFT, EYE_HEADER_RIGHT};  // each is the other turned 180°: hearts were upside down
#define SPI_HZ (20 * 1000 * 1000)  // jumper wires: 40 MHz can garble the picture

volatile int face_lost;
const int face_left = 1;  // seen 2026-12-04: the ticker started mid-face
static esp_lcd_panel_handle_t panel[2];
static SemaphoreHandle_t done;
static uint16_t *buf[2];
static int which;

static bool sent(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *d, void *ctx) {
  BaseType_t woke = pdFALSE;
  xSemaphoreGiveFromISR(done, &woke);
  return woke == pdTRUE;
}

// A transfer's "done" can be lost (a supply dip on the bus): wait at most 500 ms, so the eyes miss a frame
// instead of freezing on the last picture forever
static void wait_sent(void) {
  if (!xSemaphoreTake(done, pdMS_TO_TICKS(500))) face_lost++;
}

// Set up both displays again: a power dip (the main board starting Wi-Fi on the same USB cable) resets a display,
// which then shows random pixels until it is set up again
// The reset pulse blanks both screens for a moment (a person sees a blink), so it is used only in the first
// 30 s, when a screen that powered up late needs it; after that only the commands are sent again.
static void displays_setup(void) {
  if (esp_timer_get_time() < 30000000) {
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));
  }
  for (int i = 0; i < 2; i++) {
    esp_lcd_panel_init(panel[i]);
    esp_lcd_panel_invert_color(panel[i], true);
    esp_lcd_panel_disp_on_off(panel[i], true);
  }
}

void face_init(void) {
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
  for (int i = 0; i < 2; i++) buf[i] = heap_caps_malloc(EYE_W * BAND * 2, MALLOC_CAP_DMA);
}

void face_refresh(void) {
  for (int k = 0; k < 2; k++) wait_sent();  // both buffers' transfers finished
  displays_setup();
  xSemaphoreGive(done);
  xSemaphoreGive(done);
}

void face_fill(uint16_t color) {
  for (int i = 0; i < 2; i++)
    for (int y = 0; y < EYE_H; y += BAND) {
      wait_sent();
      for (int k = 0; k < EYE_W * BAND; k++) buf[which][k] = color;
      esp_lcd_panel_draw_bitmap(panel[i], 0, y, EYE_W, y + BAND, buf[which]);
      which ^= 1;
    }
}

// Both eyes band by band of the upright picture, so they blink and change together
void face_draw(const eye_look_t e[2]) {
  for (int y = 0; y < EYE_H; y += BAND)
    for (int i = 0; i < 2; i++) {
      int r[4];
      wait_sent();  // this buffer's last transfer has finished
      eye_draw_band(&e[i], MOUNT[i], y, BAND, buf[which], r);
      esp_lcd_panel_draw_bitmap(panel[i], r[0], r[1], r[2], r[3], buf[which]);
      which ^= 1;
    }
}
