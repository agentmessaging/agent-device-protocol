# Embedded clients

Implement the protocol independently of Node. Start with signed `device.health` on a board with secure key storage and a private transport. Constrain snapshot sizes to the board's memory budget.

- [ESP32](esp32/README.md) (experimental): ESP-IDF, outbound WebSocket over Wi-Fi, device key in (encrypted) NVS. `device.health`, and by build option the screen (text, expressions, images, video), camera, speaker and talk, Wi-Fi networks and the `activity` event; the list is in its README. The protocol core is tested against the SDK on a computer, and the firmware on a Seeed XIAO ESP32-S3 Sense (the toy).
- [Eyes](esp32-eyes/README.md): the toy's face, on a second small board with two round displays (Seeed XIAO ESP32-C5).
- [Waveshare ESP32-S3-Touch-LCD-3.49](waveshare-lcd-349/README.md): eyes, microphones and speaker on one board. Talks with its agent.

## One program per device

Each device has its own folder and builds its own program. What must be the same everywhere is shared: the protocol,
the connection, Wi-Fi and the talk logic in `esp32/main`, and the drawing of the eyes in `esp32-eyes/main`. What only
one device has is in that device's own `device.c` (the functions of `esp32/main/device.h`) and, with a screen of its
own, its `face.c`. The shared code never asks which device it runs on. `esp32/` is also the toy's program. After a
change to a shared file, build every device.
