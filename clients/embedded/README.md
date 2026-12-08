# Embedded clients

Implement the protocol independently of Node. Start with signed `device.health` on a board with secure key storage and a private transport. Constrain snapshot sizes to the board's memory budget.

- [ESP32](esp32/README.md) (experimental): ESP-IDF, outbound WebSocket over Wi-Fi, device key in (encrypted) NVS. `device.health`, and by build option the screen (text, expressions, images, video), camera, speaker and talk, Wi-Fi networks and the `activity` event; the list is in its README. The protocol core is tested against the SDK on a computer, and the firmware on a Seeed XIAO ESP32-S3 Sense (the toy).
