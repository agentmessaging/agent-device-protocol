// Eyes for an ADP board (clients/embedded/esp32 with ADP_EYES): two GC9A01 240x240 round displays on one SPI
// bus, following the "EYES <state>" lines the main board sends on the link. Seeed XIAO ESP32-C5 pins:
// SCL D8 (GPIO8), SDA D10 (GPIO10), DC D2 (GPIO25), RST D3 (GPIO7), CS D0 (GPIO1) left and D1 (GPIO0) right,
// link RX D7 (GPIO12). States: idle, hear, think, talk, sleep, setup. No line for 6 s: sleep.
// S007 expressions: "EXPR <name> <intensity 0-100> <durationMs, 0 holds it> <look or -> [<emoji or ->]". With an
// emoji the eyes become that icon. S008 text: "TEXT <fit|ticker|number> <durationMs> <text to the end of the line>".
// S009: EXPR takes the animation (or -) after the emoji; TEXT is "TEXT <style> <durationMs> <animation or -> <text>".
// S010: "JPEG <durationMs> <animation or -> <length>", then that many bytes: a picture (a video is one per frame).
// The link runs at 1 Mbit/s, for pictures. At power-on the eyes show every expression, icon and text style once,
// and a picture. 🔥 is a fire computed here, with smoke, in place of the emoji.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "draw.h"
#include "expressions.h"
#include "icons.h"
#include "text.h"
#include "motion.h"
#include "picture.h"
#include "fire.h"
#include "esp_heap_caps.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_lcd_gc9a01.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_attr.h"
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
static const eye_mount_t MOUNT[2] = {EYE_HEADER_LEFT, EYE_HEADER_RIGHT};  // each is the other turned 180°: hearts were upside down
// Display 1 is the one on the left of a person facing the toy (seen 2026-12-04: the ticker started mid-face)
enum { LEFT = 1 };
#define SPI_HZ (20 * 1000 * 1000)  // jumper wires: 40 MHz can garble the picture

static const char *TAG = "eyes";
static RTC_NOINIT_ATTR uint32_t restarts;  // since power-on: kept through a restart
static esp_lcd_panel_handle_t panel[2];
static SemaphoreHandle_t done;
static volatile int state;  // index into STATES
static volatile int64_t heard_at, junk_at;  // the last good line; the last bytes that were not one
static const char *STATES[] = {"idle", "hear", "think", "talk", "sleep", "setup"};
static portMUX_TYPE expr_lock = portMUX_INITIALIZER_UNLOCKED;
static struct {
  int index, intensity, ms, look;  // look: -1 the eyes choose, else index into LOOKS
  int icon;                        // -1 none, else index into ICONS
  int anim;                        // -1 the eyes choose, else ANIM_*
  unsigned seq;                    // changes with each new request
} expr_req;
static struct {
  int style, ms, anim;
  char text[TEXT_MAX + 1];
  unsigned seq;
} text_req;
// S010: the JPEG received, waiting for the drawing loop; a picture that comes while one waits is skipped (a video
// drops frames rather than slowing down)
static uint8_t *jpeg;
static volatile size_t jpeg_len;  // non-zero: waiting
static int jpeg_ms, jpeg_anim;
#define LINK_BAUD 1000000  // 2 Mbit/s lost whole minutes on breadboard wires between two supplies (2026-12-04)
static const char *LOOKS[] = {"center", "left", "right", "up", "down"};
static const float LOOK_XY[5][2] = {{0, 0}, {-0.8f, 0}, {0.8f, 0}, {0, -0.6f}, {0, 0.6f}};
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
  uart_config_t c = {.baud_rate = LINK_BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                     .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
  esp_err_t err = uart_driver_install(UART_NUM_1, 16384, 0, 0, NULL, 0);
  if (!err) err = uart_param_config(UART_NUM_1, &c);
  if (!err) err = uart_set_pin(UART_NUM_1, UART_PIN_NO_CHANGE, PIN_LINK_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  if (err) ESP_LOGE(TAG, "link on GPIO%d did not start: %s", PIN_LINK_RX, esp_err_to_name(err));
  char line[TEXT_MAX + 32];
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
    char name[17], look[8], icon[40] = "-", anim[8] = "-";
    int intensity, ms;
    if (!strncmp(line, "EXPR ", 5) && sscanf(line + 5, "%16s %d %d %7s %39s %7s", name, &intensity, &ms, look, icon, anim) >= 4) {
      int idx = expression_index(name), l = -1, ic = -1;
      for (int i = 0; i < 5; i++)
        if (!strcmp(look, LOOKS[i])) l = i;
      for (int i = 0; i < ICON_COUNT; i++)
        if (!strcmp(icon, ICONS[i].name)) ic = i;
      if (idx >= 0) {
        portENTER_CRITICAL(&expr_lock);
        expr_req.index = idx, expr_req.intensity = intensity, expr_req.ms = ms, expr_req.look = l, expr_req.icon = ic;
        expr_req.anim = animation_index(anim);
        expr_req.seq++;
        portEXIT_CRITICAL(&expr_lock);
        ESP_LOGI(TAG, "expression %s", name);
      }
      heard_at = esp_timer_get_time();
      continue;
    }
    int len;
    if (!strncmp(line, "JPEG ", 5) && sscanf(line + 5, "%d %7s %d", &ms, anim, &len) == 3 && len > 0 && len <= PICTURE_MAX) {
      bool take = jpeg && !jpeg_len;
      int got = 0;
      static uint8_t skip[512];
      while (got < len) {  // the bytes follow at once; a pause of 300 ms means they were lost
        int want = len - got;
        if (!take && want > (int)sizeof skip) want = sizeof skip;
        int r = uart_read_bytes(UART_NUM_1, take ? jpeg + got : skip, want, pdMS_TO_TICKS(300));
        if (r <= 0) break;
        got += r;
      }
      bytes += got;
      if (take && got == len) {
        jpeg_ms = ms, jpeg_anim = animation_index(anim);
        jpeg_len = len;
        heard_at = esp_timer_get_time();
      }
      continue;
    }
    char style[8];
    int at = 0;
    if (!strncmp(line, "TEXT ", 5) && sscanf(line + 5, "%7s %d %7s %n", style, &ms, anim, &at) == 3 && at &&
        text_style(style) >= 0) {
      portENTER_CRITICAL(&expr_lock);
      text_req.style = text_style(style), text_req.ms = ms, text_req.anim = animation_index(anim);
      strncpy(text_req.text, line + 5 + at, TEXT_MAX);
      text_req.text[TEXT_MAX] = 0;
      text_req.seq++;
      portEXIT_CRITICAL(&expr_lock);
      ESP_LOGI(TAG, "text, %s", style);
      heard_at = esp_timer_get_time();
      continue;
    }
    if (strncmp(line, "EYES ", 5)) {
      junk_at = esp_timer_get_time();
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
  jpeg = heap_caps_malloc(PICTURE_MAX, MALLOC_CAP_SPIRAM);
  uint16_t *picture = heap_caps_malloc(EYE_W * EYE_H * 2, MALLOC_CAP_SPIRAM);
  if (!jpeg || !picture) ESP_LOGW(TAG, "no PSRAM: no pictures");
  if (!picture) free(jpeg), jpeg = NULL;
  xTaskCreate(link_task, "link", 3072, NULL, 5, NULL);
  if (picture) {  // the decoder works on this board: the showcase's picture, once
    extern const uint8_t jpg0[] asm("_binary_showcase_jpg_start"), jpg1[] asm("_binary_showcase_jpg_end");
    int64_t t0 = esp_timer_get_time();
    int rc = picture_decode(jpg0, jpg1 - jpg0, picture);
    ESP_LOGI(TAG, "picture check: %d in %d ms", rc, (int)((esp_timer_get_time() - t0) / 1000));
  }
  uint16_t *buf[2] = {heap_caps_malloc(EYE_W * BAND * 2, MALLOC_CAP_DMA), heap_caps_malloc(EYE_W * BAND * 2, MALLOC_CAP_DMA)};
  // The person sees eye 0 on the left; its side towards the other eye is +x in the upright picture
  // The side towards the other eye is +x in the upright picture for the left eye, -x for the right one
  eye_look_t e[2] = {{.open = 1, .iris = 80, .pupil = 34, .color = eye_rgb(0, 200, 255), .inner = LEFT == 0 ? 1 : -1},
                     {.open = 1, .iris = 80, .pupil = 34, .color = eye_rgb(0, 200, 255), .inner = LEFT == 1 ? 1 : -1}};
  float tx = 0, ty = 0;
  int64_t next_look = 0, next_blink = 0;
  int blink_frames = 0;
  // The expression shown: index, intensity, until when (0 holds it), where the eyes look (-1 they choose)
  int expr = -1, expr_k = 100, expr_look = -1, expr_icon = -1;
  int64_t expr_until = 0;
  unsigned expr_seen = 0;
  static const struct { int style; const char *text; int ms, anim; } SHOW_TEXT[] = {
      {TEXT_NUMBER, "33%", 2500, ANIM_PULSE}, {TEXT_FIT, "WHAT!!", 2500, ANIM_SHAKE}, {TEXT_FIT, "OMG", 2500, ANIM_BOUNCE},
      {TEXT_TICKER, "BREAKING NEWS", 12000, ANIM_NONE}};
  enum { SHOWCASE_TEXT = EXPRESSIONS + ICON_COUNT + 4, SHOWCASE_END = SHOWCASE_TEXT + 1 };  // then one picture
  extern const uint8_t showcase_jpg[] asm("_binary_showcase_jpg_start"), showcase_end[] asm("_binary_showcase_jpg_end");
  bool pic_on = false;
  int64_t pic_until = 0;
  int pic_anim = ANIM_NONE;
  static text_t text;  // the text shown when text_on
  bool text_on = false;
  int64_t text_until = 0;
  unsigned text_seen = 0;
  int last_shown = -1;
  int64_t icon_since = 0;
  int expr_anim = -1, text_anim = ANIM_NONE;  // S009: -1 the eyes choose
  int64_t item_since = 0;                     // when what is shown now started, for its motion
  bool demo = false;  // what is shown comes from the power-on showcase, which plays even without the link
  const int LOVE = expression_index("love");
  int heart = -1, flames = -1;
  for (int i = 0; i < ICON_COUNT; i++) {
    if (!strcmp(ICONS[i].name, "\xe2\x9d\xa4\xef\xb8\x8f")) heart = i;  // ❤️
    if (!strcmp(ICONS[i].name, "\xf0\x9f\x94\xa5")) flames = i;  // 🔥
  }
  static fire_t fire;
  int64_t fire_at = 0;  // the fire's own clock: one step a 30th of a second, whatever the frame rate
  bool burning = false;
  int showcase = 0;  // the next step of the power-on showcase: the expressions, then the icons
  int which = 0;
  // A restart that was not a power-on says why on the screens for 3 s, so it shows without a computer: POWER (the
  // supply dipped), CRASH (a fault or a watchdog) or RESTART, with how many since power-on
  esp_reset_reason_t why = esp_reset_reason();
  if (why == ESP_RST_POWERON || why == ESP_RST_USB) restarts = 0;
  else if (why != ESP_RST_SW) {
    restarts++;
    const char *what = why == ESP_RST_BROWNOUT ? "POWER" : why == ESP_RST_PANIC || why == ESP_RST_INT_WDT ||
                       why == ESP_RST_TASK_WDT || why == ESP_RST_WDT ? "CRASH" : "RESTART";
    char words[24];
    snprintf(words, sizeof words, "%s x%u", what, (unsigned)restarts);
    ESP_LOGW(TAG, "restarted, reason %d: %s", why, words);
    static text_t say;
    text_set(&say, TEXT_LABEL, words, 0);  // drawn once, so it must not run
    text_frame(&say, 0);
    for (int i = 0; i < 2; i++) {
      eye_look_t blank = {.color = eye_rgb(255, 140, 0), .overlay = text_pixel, .overlay_ctx = &say, .eye = i == LEFT ? 0 : 1};
      for (int y = 0; y < EYE_H; y += BAND) {
        int r[4];
        wait_sent();
        eye_draw_band(&blank, MOUNT[i], y, BAND, buf[which], r);
        esp_lcd_panel_draw_bitmap(panel[i], r[0], r[1], r[2], r[3], buf[which]);
        which ^= 1;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(3000));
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
    // Asleep while bytes still arrive that are not lines: the link is noisy, not off. Say so now and then
    static int64_t noise_told;
    if (s == SLEEP && !text_on && now - junk_at < 2000000 && now - noise_told > 10000000) {
      text_set(&text, TEXT_LABEL, "LINK NOISE", now);
      text_on = true, text_until = now + 3000000, text_anim = ANIM_NONE, noise_told = now, demo = true;  // shown while asleep
      ESP_LOGW(TAG, "asleep with a noisy link");
    }
    // A new expression from the link replaces the current one, and ends the showcase
    portENTER_CRITICAL(&expr_lock);
    bool fresh = expr_req.seq != expr_seen;
    int ri = expr_req.index, rk = expr_req.intensity, rms = expr_req.ms, rl = expr_req.look, ric = expr_req.icon;
    int ran = expr_req.anim, rtan = text_req.anim;
    expr_seen = expr_req.seq;
    bool fresh_text = text_req.seq != text_seen;
    static char req_text[TEXT_MAX + 1];
    int text_style_req = text_req.style, text_ms = text_req.ms;
    if (fresh_text) memcpy(req_text, text_req.text, sizeof req_text);
    text_seen = text_req.seq;
    portEXIT_CRITICAL(&expr_lock);
    // A new text replaces the expression; a new expression replaces the text. Both end the showcase.
    if (fresh_text) {
      text_set(&text, text_style_req, req_text, now);
      text_anim = rtan < 0 ? ANIM_NONE : rtan, item_since = now;
      text_on = true, text_until = text_ms ? now + text_read_ms(&text, text_ms) * 1000LL : 0, expr = -1, showcase = SHOWCASE_END;
      demo = false;
    } else if (text_on && text_until && now > text_until) {
      text_on = false;
    }
    if (fresh) text_on = false, demo = false;
    if (fresh) {
      expr = ri, expr_k = rk, expr_look = rl, expr_icon = ric, expr_until = rms ? now + rms * 1000LL : 0;
      expr_anim = ran, item_since = now;
      showcase = SHOWCASE_END;
    } else if (expr >= 0 && expr_until && now > expr_until) {
      expr = -1;
    }
    // A picture replaces the expression and the text; a new expression or text replaces the picture
    bool fresh_pic = jpeg_len != 0;
    if (fresh_pic || (!pic_on && !text_on && expr < 0 && showcase == SHOWCASE_TEXT && picture)) {
      const uint8_t *src = fresh_pic ? jpeg : showcase_jpg;
      size_t n = fresh_pic ? jpeg_len : (size_t)(showcase_end - showcase_jpg);
      int ms = fresh_pic ? jpeg_ms : 4000;
      int64_t t0 = esp_timer_get_time();
      int rc = picture ? picture_decode(src, n, picture) : -99;
      if (!rc) {
        pic_on = true, pic_until = ms ? now + ms * 1000LL : 0, item_since = now;
        pic_anim = fresh_pic && jpeg_anim >= 0 ? jpeg_anim : fresh_pic ? ANIM_NONE : ANIM_FLOAT;
        expr = -1, text_on = false, demo = !fresh_pic;
        if (fresh_pic) showcase = SHOWCASE_END;
      }
      if (!fresh_pic) showcase = SHOWCASE_END;
      static int told;
      if (told++ < 3) ESP_LOGI(TAG, "picture %u bytes: %d in %d ms", (unsigned)n, rc, (int)((esp_timer_get_time() - t0) / 1000));
      jpeg_len = 0;
    } else if (pic_on && pic_until && now > pic_until) {
      pic_on = false;
    }
    if (fresh || fresh_text) pic_on = false;
    if (!text_on && !pic_on && expr < 0 && showcase >= EXPRESSIONS + ICON_COUNT && showcase < SHOWCASE_TEXT) {  // then the text
      int k = showcase++ - EXPRESSIONS - ICON_COUNT;
      text_set(&text, SHOW_TEXT[k].style, SHOW_TEXT[k].text, now);
      text_on = true, text_until = now + SHOW_TEXT[k].ms * 1000LL, demo = true;
      text_anim = SHOW_TEXT[k].anim, item_since = now;
    }
    if (!text_on && !pic_on && expr < 0 && showcase < EXPRESSIONS + ICON_COUNT) {  // power-on: every expression 1.2 s, icon 1 s
      bool face = showcase < EXPRESSIONS;
      expr = face ? showcase : 0, expr_icon = face ? -1 : showcase - EXPRESSIONS, expr_k = 100, expr_look = -1;
      expr_until = now + (face ? 1200000 : expr_icon == flames ? 4000000 : 1000000);  // an icon long enough to see it move
      showcase++, demo = true;
      expr_anim = -1, item_since = now;
    }
    if (expr < 0) expr_icon = -1;
    if (expr < 0 && !text_on && !pic_on) demo = false;
    // The board's own states clear what the link sent; the showcase's last item still plays to its end
    if ((s == SLEEP || s == SETUP) && !demo) expr = -1, expr_icon = -1, text_on = false, pic_on = false;
    bool texting = text_on && s != HEAR;  // the listening sign comes first
    bool showing = pic_on && s != HEAR;
    if (texting) text_frame(&text, now);
    float t = now / 1e6f;
    eye_target_t g[2];
    bool wander = false;
    if (expr >= 0 && s != HEAR) {  // the expression, with the device's reflexes under it
      for (int i = 0; i < 2; i++) expression_target(expr, i, expr_k / 100.0f, &g[i]);
      if (expr_look >= 0)
        tx = LOOK_XY[expr_look][0], ty = LOOK_XY[expr_look][1];
      else if (g[0].has_look)
        tx = g[0].look_x, ty = g[0].look_y;
      else
        wander = true;
      if (s == TALK) g[0].pupil = g[1].pupil = g[0].pupil + 6 * sinf(t * 9);
    } else {
      for (int i = 0; i < 2; i++) expression_target(0, i, 0, &g[i]);  // neutral, coloured by the state
      for (int i = 0; i < 2; i++) {
        eye_target_t *n = &g[i];
        switch (s) {
          case HEAR: n->iris = 92; n->pupil = 44; n->r = 40; n->g = 255; n->b = 140; tx = 0; ty = 0; break;  // wide, at you
          case THINK: n->iris = 76; n->pupil = 26; n->r = 170; n->g = 90; n->b = 255; tx = 0.7f; ty = -0.7f; break;
          case TALK: n->pupil = 32 + 8 * sinf(t * 9); n->r = 255; n->g = 190; n->b = 40; tx = 0; ty = 0.1f; break;
          case SLEEP: n->open = 0.03f; n->r = 60; n->g = 120; n->b = 220; break;  // closed: a thin line
          case SETUP: n->r = 255; n->g = 140; n->b = 0; n->open = fmodf(t, 1.4f) < 0.7f ? 1 : 0.15f; break;
          default: wander = true;
        }
      }
    }
    if (wander && now > next_look) {  // look around now and then
      tx = rnd(-0.8f, 0.8f);
      ty = rnd(-0.5f, 0.5f);
      next_look = now + (int64_t)(rnd(1.2f, 4.0f) * 1e6f);
    }
    // Blink: at least two frames closed, so it shows even at a few frames a second; not over hearts or arcs
    if (s != SLEEP && s != SETUP && now > next_blink) {
      blink_frames = 2;
      next_blink = now + (int64_t)(rnd(2.5f, 6.0f) * 1e6f);
    }
    int shown = expr_icon >= 0 ? expr_icon : expr == LOVE ? heart : -1;  // love is the ❤️ emoji
    if (shown != last_shown) icon_since = now, last_shown = shown;  // the motion starts when the icon appears
    bool icon = expr >= 0 && shown >= 0 && s != HEAR;  // the listening sign comes first
    bool was_burning = burning;
    burning = icon && shown == flames && picture && !showing;
    if (burning) {
      if (!was_burning) {  // lit before it shows
        fire_start(&fire, esp_random());
        for (int k = 0; k < 60; k++) fire_step(&fire);
        fire_at = now;
      }
      for (int k = 0; fire_at < now && k < 4; k++) fire_step(&fire), fire_at += 33333;
      if (fire_at < now) fire_at = now;  // a slow frame: the fire does not race to catch up
      fire_draw(&fire, picture);
    }
    // S009: what is shown moves as the controller asked; else an icon as suits it, eyes and text stay still
    int kind = showing ? pic_anim : texting ? text_anim : expr < 0 || s == HEAR ? ANIM_NONE : expr_anim >= 0 ? expr_anim
               : burning ? ANIM_NONE : icon ? icon_animation(ICONS[shown].name) : ANIM_NONE;
    motion_t motion;
    animation_at(kind, (int)((now - (icon && expr_anim < 0 && !texting && !showing ? icon_since : item_since)) / 1000), &motion);
    for (int i = 0; i < 2; i++) {
      e[i].overlay = texting ? text_pixel : NULL, e[i].overlay_ctx = &text, e[i].eye = i == LEFT ? 0 : 1;
      e[i].icon = icon && !burning ? ICONS[shown].px : NULL;
      e[i].picture = showing || burning ? picture : NULL;
      e[i].icon_palette = icon ? ICONS[shown].palette : NULL;
      e[i].move_dx = motion.dx, e[i].move_dy = motion.dy, e[i].move_scale = motion.scale, e[i].move_fade = motion.fade;
      bool blink = !icon && blink_frames > 0 && g[i].shape == EYE_ROUND && g[i].open > 0.2f;
      e[i].look_x = approach(e[i].look_x, tx, 0.35f);
      e[i].look_y = approach(e[i].look_y, ty, 0.35f);
      e[i].open = blink ? 0.05f : approach(e[i].open, g[i].open, 0.6f);
      e[i].iris = approach(e[i].iris, g[i].iris, 0.35f);
      e[i].pupil = approach(e[i].pupil, g[i].pupil, 0.4f);
      e[i].tilt = approach(e[i].tilt, g[i].tilt, 0.5f);
      e[i].lower = approach(e[i].lower, g[i].lower, 0.5f);
      e[i].shape = g[i].shape;
      e[i].color = eye_rgb(g[i].r, g[i].g, g[i].b);
    }
    if (blink_frames > 0) blink_frames--;
    // Both eyes band by band of the upright picture, so they blink and change together
    for (int y = 0; y < EYE_H; y += BAND)
      for (int i = 0; i < 2; i++) {
        int r[4];
        wait_sent();  // this buffer's last transfer has finished
        eye_draw_band(&e[i], MOUNT[i], y, BAND, buf[which], r);
        esp_lcd_panel_draw_bitmap(panel[i], r[0], r[1], r[2], r[3], buf[which]);
        which ^= 1;
      }
    frames++;
  }
}
