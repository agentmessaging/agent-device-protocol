// Debug build only (ADP_DOCTOR): every log line also goes over Wi-Fi as UDP to the owner's log host, and
// the USB console takes test commands, so a test needs no one at the board. Commands come only from the
// USB cable (physical access): "talk" starts a recording as a talk-button press does, under the sign.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "esp_app_desc.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "sdkconfig.h"

void adp_board_talk_now(void);  // board_audio.c
void adp_board_hear_now(int ms);
void adp_board_volume(int percent);
#if CONFIG_ADP_SETUP_MODE
void adp_net_new_setup_code(void);  // networks.c
#endif

static int sock = -1;
static struct sockaddr_in to;
static vprintf_like_t original;

static int log_both(const char *fmt, va_list ap) {
  va_list copy;
  va_copy(copy, ap);
  int n = original(fmt, ap);
  if (sock >= 0) {
    char line[256];
    int len = vsnprintf(line, sizeof line, fmt, copy);
    if (len > 0) sendto(sock, line, len < (int)sizeof line ? len : (int)sizeof line - 1, MSG_DONTWAIT, (struct sockaddr *)&to, sizeof to);
  }
  va_end(copy);
  return n;
}

static void run(const char *cmd) {
    if (0) {
#if CONFIG_ADP_MICROPHONE || CONFIG_ADP_SPEAKER  // board_audio.c is built only with one of them
    } else if (!strcmp(cmd, "talk")) {
      ESP_LOGI("debug", "Console: talk");
      adp_board_talk_now();
    } else if (!strcmp(cmd, "hear")) {
      // Records 6 s under the sign without stopping playback: the board hears its own speaker
      ESP_LOGI("debug", "Console: hear");
      adp_board_hear_now(6000);
    } else if (!strcmp(cmd, "beep")) {
      extern void adp_board_beep(void);  // board_audio.c
      ESP_LOGI("debug", "Console: beep");
      adp_board_beep();
    } else if (!strncmp(cmd, "vol ", 4)) {
      // Speaker volume in percent until the next restart, to find the loudest clean level by ear
      adp_board_volume(atoi(cmd + 4));
      ESP_LOGI("debug", "Console: volume %d%%", atoi(cmd + 4));
#endif
#if CONFIG_ADP_LIGHTS && !CONFIG_ADP_LIGHT_RING
    } else if (!strncmp(cmd, "led ", 4)) {
      extern bool adp_lights_test(const char *name, int duty);  // board_lights.c
      char name[12] = {0};
      int duty = 255;
      sscanf(cmd + 4, "%11s %d", name, &duty);
      ESP_LOGI("debug", "Console: led %s %d: %s", name, duty, adp_lights_test(name, duty) ? "held 10 s" : "unknown LED");
#endif
#if CONFIG_ADP_SETUP_MODE
    } else if (!strcmp(cmd, "setup-code")) {
      ESP_LOGI("debug", "Console: new setup code");  // the code itself goes to the USB console only
      adp_net_new_setup_code();
#endif
    } else if (*cmd) {
      ESP_LOGW("debug", "Console: unknown command '%s' (talk, hear, beep, vol N, setup-code)", cmd);
    }
}

static void commands(void *arg) {
  char cmd[32];
  int n = 0;
  for (;;) {
    uint8_t c;
    if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) continue;
    if (c != '\n' && c != '\r') {
      if (n < (int)sizeof cmd - 1) cmd[n++] = (char)c;
      continue;
    }
    cmd[n] = 0;
    n = 0;
    run(cmd);
  }
}

// The same commands over Wi-Fi, so a board on a charger can be tested: UDP on the log host's port + 1, taken
// only from the log host's address. setup-code is USB only (it prints the code on the USB console)
static void net_commands(void *arg) {
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in me = {.sin_family = AF_INET, .sin_port = htons(ntohs(to.sin_port) + 1), .sin_addr.s_addr = htonl(INADDR_ANY)};
  if (s < 0 || bind(s, (struct sockaddr *)&me, sizeof me)) {
    ESP_LOGW("debug", "Commands over Wi-Fi did not start");
    vTaskDelete(NULL);
  }
  ESP_LOGI("debug", "Commands over Wi-Fi on UDP %d from %s", ntohs(me.sin_port), inet_ntoa(to.sin_addr));
  for (;;) {
    char cmd[32];
    struct sockaddr_in from;
    socklen_t l = sizeof from;
    int n = recvfrom(s, cmd, sizeof cmd - 1, 0, (struct sockaddr *)&from, &l);
    if (n <= 0 || from.sin_addr.s_addr != to.sin_addr.s_addr) continue;
    while (n && (cmd[n - 1] == '\n' || cmd[n - 1] == '\r')) n--;
    cmd[n] = 0;
    if (strcmp(cmd, "setup-code")) run(cmd);
  }
}

// The log host, before the self-check: its lines (printf, not ESP_LOG) are sent with adp_board_netlog_line.
// UDP sends made before Wi-Fi is up are dropped, so the result lines after the Wi-Fi check arrive
void adp_board_netlog_start(void) {
  if (sock >= 0 || !*CONFIG_ADP_LOG_HOST) return;
  char host[16] = {0};
  int port = 0;
  if (sscanf(CONFIG_ADP_LOG_HOST, "%15[0-9.]:%d", host, &port) == 2 && inet_pton(AF_INET, host, &to.sin_addr) == 1) {
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    sock = socket(AF_INET, SOCK_DGRAM, 0);
  }
}

void adp_board_netlog_line(const char *line) {
  if (sock >= 0) sendto(sock, line, strlen(line), MSG_DONTWAIT, (struct sockaddr *)&to, sizeof to);
}

#if CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP
// ADP_UPDATE_URL: install the file there when its build differs from this one. Test boards only (see Kconfig).
static void updates(void *arg) {
  const esp_app_desc_t *me = esp_app_get_description();
  esp_log_level_set("HTTP_CLIENT", ESP_LOG_NONE);  // this Mac off or no file offered is normal: no error every 30 s
  esp_log_level_set("esp_https_ota", ESP_LOG_WARN);
  for (;; vTaskDelay(pdMS_TO_TICKS(30000))) {
    esp_http_client_config_t http = {.url = CONFIG_ADP_UPDATE_URL, .timeout_ms = 5000};
    esp_https_ota_config_t c = {.http_config = &http};
    esp_https_ota_handle_t h = NULL;
    if (esp_https_ota_begin(&c, &h) != ESP_OK) continue;  // no file offered, or this Mac is off
    esp_app_desc_t next;
    if (esp_https_ota_get_img_desc(h, &next) != ESP_OK || !memcmp(next.app_elf_sha256, me->app_elf_sha256, 32)) {
      esp_https_ota_abort(h);
      continue;
    }
    ESP_LOGI("debug", "Update: installing the build from %s", CONFIG_ADP_UPDATE_URL);
    esp_err_t e;
    while ((e = esp_https_ota_perform(h)) == ESP_ERR_HTTPS_OTA_IN_PROGRESS) {
    }
    if (e == ESP_OK && esp_https_ota_is_complete_data_received(h) && esp_https_ota_finish(h) == ESP_OK) {
      ESP_LOGI("debug", "Update: installed, restarting");
      vTaskDelay(pdMS_TO_TICKS(500));
      esp_restart();
    }
    ESP_LOGW("debug", "Update: failed (%s), keeping this build", esp_err_to_name(e));
    esp_https_ota_abort(h);
  }
}
#endif

// After Wi-Fi is up
void adp_board_debug_start(void) {
#if CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
  esp_ota_mark_app_valid_cancel_rollback();  // this build started and joined Wi-Fi: keep it
#endif
#if CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP
  if (*CONFIG_ADP_UPDATE_URL) xTaskCreate(updates, "updates", 8192, NULL, 3, NULL);
#endif
  if (*CONFIG_ADP_LOG_HOST) {
    adp_board_netlog_start();
    char host[16] = {0};
    int port = 0;
    if (sock >= 0 && sscanf(CONFIG_ADP_LOG_HOST, "%15[0-9.]:%d", host, &port) == 2) {
      original = esp_log_set_vprintf(log_both);
      ESP_LOGI("debug", "Logs also go to %s", CONFIG_ADP_LOG_HOST);
    } else {
      ESP_LOGW("debug", "ADP_LOG_HOST must be IPV4:PORT");
    }
  }
  if (sock >= 0) xTaskCreate(net_commands, "net-console", 6144, NULL, 4, NULL);
  usb_serial_jtag_driver_config_t c = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
  if (usb_serial_jtag_driver_install(&c) == ESP_OK) xTaskCreate(commands, "console", 6144, NULL, 4, NULL);
}
