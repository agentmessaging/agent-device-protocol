// Eyes link (board_eyes.h). The state is sent when it changes and again every 2 s, so an eyes board that
// starts later, or misses a line, catches up. Lines are plain text at 115200 baud on ADP_EYES_TX only.
#include "board_eyes.h"

#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if CONFIG_ESP_CONSOLE_UART && CONFIG_ESP_CONSOLE_UART_NUM == 0 && CONFIG_ADP_EYES_TX == 43
#error "ADP_EYES_TX 43 is the console's pin: set the console to USB Serial/JTAG (CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG)"
#endif

#define PORT UART_NUM_1
#define THINK_US (20 * 1000000LL)  // longest wait for an answer before the eyes go back to idle

static const char *TAG = "eyes";
static volatile bool started, connected, setup, hearing, talking;
static volatile int64_t think_until;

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
      uart_write_bytes(PORT, line, n);
      if (s != sent) ESP_LOGI(TAG, "%s", s);
      sent = s;
      sent_at = now;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void adp_eyes_init(void) {
  uart_config_t c = {.baud_rate = 115200, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                     .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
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
  uart_write_bytes(PORT, line, n);  // the driver serialises this with the state lines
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
  uart_write_bytes(PORT, line, n);
  ESP_LOGI(TAG, "text, %s", style);
  return 0;
}
