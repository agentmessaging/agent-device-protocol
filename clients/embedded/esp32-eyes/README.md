# Eyes for an ADP board

The drawing is the same on every board; each board's screens are one file, `main/face_*.c`, chosen in menuconfig.

A second small board that draws two eyes and follows the main board's state. The main board runs
[`../esp32`](../esp32) with `ADP_EYES` on: it sends one line, `EYES <state>`, on a UART when its state changes
and every 2 seconds. This board only listens.

| State | Eyes |
| --- | --- |
| `idle` | look around, blink |
| `hear` | wide, look at you (recording) |
| `think` | narrowed, look up and aside: concentrating (the clip went to the agent) |
| `talk` | the pupils pulse (speech playing) |
| `sleep` | closed, a thin line (not connected, or no line for 6 s) |
| `setup` | slow blink (Bluetooth setup mode) |

The eyes are always the same blue. A state or a feeling shows in their shape and movement, never in a new colour,
because a colour that changes for a reason a person cannot read is confusing. The one exception is `angry`, which is
red. Text is drawn in the same blue. A status light, if a toy needs one, is a separate LED, not the eyes.

## Wiring (Seeed XIAO ESP32-C5, two GC9A01 1.28" round displays)

| Display | C5 |
| --- | --- |
| VCC, GND | 3V3, GND |
| SCL | D8 (GPIO8) |
| SDA | D10 (GPIO10) |
| DC | D2 (GPIO25) |
| RST | D3 (GPIO7), both displays |
| CS | D0 (GPIO1) left, D1 (GPIO0) right |

Link: main board TX (XIAO ESP32-S3 D6, GPIO43) through 1 kOhm to the C5's D7 (GPIO12), and GND to GND. One power
source: the main board's 5V to the C5's 5V, and only one USB cable plugged in at a time.

A device with its own screen can draw the same eyes inside its own program: see
[Waveshare ESP32-S3-Touch-LCD-3.49](../waveshare-lcd-349/README.md). It supplies `face.h`'s screen and link functions;
`test/wide_preview.c` draws every face on a computer as that screen shows it.

## Build (XIAO ESP32-C5)

```bash
idf.py set-target esp32c5 && idf.py build flash
```

On the XIAO ESP32-C5 the SPI bus runs without DMA: with DMA the displays received nothing (both with ESP-IDF 5.5.6
and with Arduino_GFX), while the same pins driven by software worked. The displays are mounted turned, pins toward
the C5 (`MOUNT` in `main/face_gc9a01.c`). Each eye shows red, green and blue at start-up, to check the wiring.

The main board's console moves to USB Serial/JTAG (its default UART pin is the link). The eye picture is
`main/draw.c`; `cc -I main test/draw_test.c main/draw.c -o /tmp/draw_test && /tmp/draw_test` checks it on a computer.
