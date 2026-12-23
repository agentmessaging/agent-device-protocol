// The toy's eyes board (Seeed XIAO ESP32-C5): the main board's lines on a UART, RX D7 (GPIO12)
#include "driver/uart.h"
#include "face.h"
#include "freertos/FreeRTOS.h"

#define PIN_LINK_RX 12
#define LINK_BAUD 1000000  // 2 Mbit/s lost whole minutes on breadboard wires between two supplies (2026-12-04)

const bool link_is_wire = true;

int link_read(void *to, int bytes, int ms) { return uart_read_bytes(UART_NUM_1, to, bytes, pdMS_TO_TICKS(ms)); }

esp_err_t link_start(void) {
  uart_config_t c = {.baud_rate = LINK_BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                     .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
  esp_err_t err = uart_driver_install(UART_NUM_1, 16384, 0, 0, NULL, 0);
  if (!err) err = uart_param_config(UART_NUM_1, &c);
  if (!err) err = uart_set_pin(UART_NUM_1, UART_PIN_NO_CHANGE, PIN_LINK_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  return err;
}

void app_main(void) {
  face_init();
  eyes_run(NULL);
}
