// Eyes link (board_eyes.h). The state is sent when it changes and again every 2 s, so an eyes board that
// starts later, or misses a line, catches up. Lines are plain text at 2 Mbit/s on ADP_EYES_TX only; a JPEG line is
// followed by the picture's bytes (S010), and one lock keeps every line and picture whole.
#include "board_eyes.h"

#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "adp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#if CONFIG_ESP_CONSOLE_UART && CONFIG_ESP_CONSOLE_UART_NUM == 0 && CONFIG_ADP_EYES_TX == 43
#error "ADP_EYES_TX 43 is the console's pin: set the console to USB Serial/JTAG (CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG)"
#endif

#define PORT UART_NUM_1
#define BAUD 2000000  // the eyes board's LINK_BAUD
#define THINK_US (20 * 1000000LL)  // longest wait for an answer before the eyes go back to idle

static const char *TAG = "eyes";
static volatile bool started, connected, setup, hearing, talking;
static volatile int64_t think_until;
static volatile unsigned cancel;  // any other expression, text or picture stops the clip playing
static SemaphoreHandle_t wlock;  // one writer at a time: a picture's bytes never have a line inside them

static void send(const void *a, int an, const void *b, int bn) {
  xSemaphoreTake(wlock, portMAX_DELAY);
  uart_write_bytes(PORT, a, an);
  if (bn) uart_write_bytes(PORT, b, bn);
  xSemaphoreGive(wlock);
}

static const char *state(void) {
  if (setup) return "setup";
  if (hearing) return "hear";
  if (talking) return "talk";
  if (esp_timer_get_time() < think_until) return "think";
  return "idle";
}

static void run(void *arg) {
  const char *sent = NULL;
  int64_t sent_at = 0;
  for (;;) {
    const char *s = state();
    int64_t now = esp_timer_get_time();
    if (s != sent || now - sent_at > 2000000) {
      char line[24];
      int n = snprintf(line, sizeof line, "EYES %s\n", s);
      send(line, n, NULL, 0);
      if (s != sent) ESP_LOGI(TAG, "%s", s);
      sent = s;
      sent_at = now;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void adp_eyes_init(void) {
  uart_config_t c = {.baud_rate = BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                     .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
  wlock = xSemaphoreCreateMutex();
  // Small buffers: internal RAM is short, and the camera needs a 16 KB block of it (2026-12-04)
  if (uart_driver_install(PORT, 256, 256, 0, NULL, 0) || uart_param_config(PORT, &c) ||
      uart_set_pin(PORT, CONFIG_ADP_EYES_TX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE)) {
    ESP_LOGW(TAG, "The eyes link on GPIO%d did not start", CONFIG_ADP_EYES_TX);
    return;
  }
  started = true;
  xTaskCreate(run, "eyes", 2560, NULL, 2, NULL);
}

const char *const adp_eyes_icons[] = {
#include "icons.inc"
};
const int adp_eyes_icon_count = sizeof adp_eyes_icons / sizeof *adp_eyes_icons;

const char *const adp_eyes_animations[7] = {"none", "pulse", "bounce", "fade", "shake", "float", "rise"};

int adp_eyes_express(const char *name, float intensity, int duration_ms, const char *look, const char *icon,
                     const char *animation, void *user) {
  if (!started) return -1;
  char line[112];  // the eyes board reads lines of up to 231 bytes; an icon is at most 32
  int n = snprintf(line, sizeof line, "EXPR %s %d %d %s %s %s\n", name, (int)(intensity * 100 + 0.5f), duration_ms,
                   *look ? look : "-", *icon ? icon : "-", *animation ? animation : "-");
  cancel++;  // a clip stops for the expression
  send(line, n, NULL, 0);
  ESP_LOGI(TAG, "expression %s", name);
  return 0;
}

void adp_eyes_connected(bool on) { connected = on; }
void adp_eyes_setup(bool on) { setup = on; }
void adp_eyes_talking(bool on) {
  talking = on;
  if (on) think_until = 0;
}
void adp_eyes_hearing(bool on, bool spoke) {
  hearing = on;
  if (!on && spoke) think_until = esp_timer_get_time() + THINK_US;
}

const char *const adp_eyes_text_styles[3] = {"fit", "ticker", "number"};

int adp_eyes_text(const char *text, const char *style, int duration_ms, const char *animation, void *user) {
  if (!started) return -1;
  char line[240];  // the eyes board reads lines of up to 231 bytes: the text is at most 200
  int n = snprintf(line, sizeof line, "TEXT %s %d %s %s", style, duration_ms, *animation ? animation : "-", text);
  if (n < 0 || n >= (int)sizeof line - 1) return -1;
  for (int i = 0; i < n; i++)
    if (line[i] == '\n' || line[i] == '\r') line[i] = ' ';  // one line on the link
  line[n++] = '\n';
  cancel++;
  send(line, n, NULL, 0);
  ESP_LOGI(TAG, "text, %s", style);
  return 0;
}

// S010 pictures: "JPEG <durationMs> <animation or -> <length>" and the bytes. The eyes board skips a picture that
// comes while it still decodes the last one.
static void send_picture(const unsigned char *jpeg, size_t len, int duration_ms, const char *animation) {
  char line[48];
  int n = snprintf(line, sizeof line, "JPEG %d %s %u\n", duration_ms, *animation ? animation : "-", (unsigned)len);
  send(line, n, jpeg, (int)len);
}

int adp_eyes_picture(const unsigned char *jpeg, size_t len, int duration_ms, const char *animation, void *user) {
  if (!started || len > 300 * 1024) return -1;  // the eyes board's PICTURE_MAX
  cancel++;
  send_picture(jpeg, len, duration_ms, animation);
  ESP_LOGI(TAG, "picture, %u bytes", (unsigned)len);
  return 0;
}

// S010 clips: one picture at a time, at the clip's pace. Late pictures are skipped, so the clip keeps its length.
typedef struct {
  unsigned char *clip;
  size_t len;
  int fps;
  bool loop;
} clip_t;
static QueueHandle_t clips;  // the next clip, waiting

static void play_clip(const clip_t *c) {
  size_t *at = heap_caps_malloc((ADP_MAX_VIDEO_FRAMES + 1) * sizeof *at, MALLOC_CAP_SPIRAM);  // not internal RAM
  int n = 0, last = -1, sent = 0;
  if (!at) return;
  for (size_t p = 0; p < c->len && n < ADP_MAX_VIDEO_FRAMES; p = adp_mjpeg_next(c->clip, c->len, p)) at[n++] = p;
  at[n] = c->len;
  unsigned gen = cancel;
  int hold = 2000 / c->fps + 300;  // a picture stays this long if the next is late; after the last, the face is back
  int64_t t0 = esp_timer_get_time();
  while (cancel == gen && !uxQueueMessagesWaiting(clips)) {
    int k = (int)((esp_timer_get_time() - t0) * c->fps / 1000000);
    if (k >= n) {
      if (!c->loop) break;
      t0 = esp_timer_get_time(), last = -1;
      continue;
    }
    if (k != last) send_picture(c->clip + at[k], at[k + 1] - at[k], hold, "-"), last = k, sent++;
    int64_t wait = t0 + (int64_t)(k + 1) * 1000000 / c->fps - esp_timer_get_time();
    if (wait > 0) vTaskDelay(pdMS_TO_TICKS(wait / 1000) + 1);
  }
  ESP_LOGI(TAG, "clip: %d pictures, %d sent", n, sent);
  free(at);
}

static void video_task(void *arg) {
  for (;;) {
    clip_t c;
    xQueueReceive(clips, &c, portMAX_DELAY);
    play_clip(&c);
    free(c.clip);
  }
}

int adp_eyes_video(unsigned char *clip, size_t len, int fps, bool loop, void *user) {
  if (started && !clips) {
    clips = xQueueCreate(1, sizeof(clip_t));
    xTaskCreate(video_task, "clip", 3072, NULL, 3, NULL);
  }
  clip_t c = {clip, len, fps, loop};
  if (!started || xQueueSend(clips, &c, 0) != pdTRUE) {  // one clip waits at most: the one playing stops for it
    free(clip);
    return -1;
  }
  return 0;
}
