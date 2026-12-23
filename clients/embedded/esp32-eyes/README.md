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

## One board with its own screen: Waveshare ESP32-S3-Touch-LCD-3.49

An ESP32-S3 (16 MB flash, 8 MB PSRAM) with a 640 x 172 touch screen, two microphones, a speaker output, a motion
sensor, a clock, an SD slot and a battery connector. No camera. Both eyes are drawn on the one screen, so there are no
wires. For **version 2** (Rev1.1 on the circuit board, every unit shipped since June 2026); on version 1 the backlight
and reset are on other pins and the screen stays dark.

| Part | Pins |
| --- | --- |
| Screen AXS15231B, QSPI | CS 9, SCLK 10, D0-D3 11-14; reset: expander pin 5 |
| Backlight | GPIO42 (low is bright), and expander pin 1 high |
| I/O expander TCA9554 (0x20) | SDA 47, SCL 48; pin 6 keeps the board on when it runs from its battery |

```bash
idf.py -B build-ws -D SDKCONFIG=build-ws/sdkconfig -D SDKCONFIG_DEFAULTS=sdkconfig.defaults.waveshare-lcd-349 build
idf.py -B build-ws -p PORT flash
```

Flashing replaces the factory program. Copy it first, to be able to put it back:
`esptool.py -p PORT read_flash 0 0x1000000 factory.bin` (and `write_flash 0 factory.bin`). The copy also holds any
Wi-Fi password the board was given: keep it private.

This is the first step, the eyes alone: no Wi-Fi, no sound, no agent yet. They look around and blink. The lines of the
link work over the board's USB port, for example `EYES think`, `EXPR happy 100 3000 -` or `TEXT fit 5000 - HELLO`.
A `fit` text shows once on each half, as it does on two displays. The picture can be turned with `EYES_FLIP`.
`test/wide_preview.c` draws every face on a computer as this screen shows it.

## Build (XIAO ESP32-C5)

```bash
idf.py set-target esp32c5 && idf.py build flash
```

On the XIAO ESP32-C5 the SPI bus runs without DMA: with DMA the displays received nothing (both with ESP-IDF 5.5.6
and with Arduino_GFX), while the same pins driven by software worked. The displays are mounted turned, pins toward
the C5 (`MOUNT` in `main/face_gc9a01.c`). Each eye shows red, green and blue at start-up, to check the wiring.

The main board's console moves to USB Serial/JTAG (its default UART pin is the link). The eye picture is
`main/draw.c`; `cc -I main test/draw_test.c main/draw.c -o /tmp/draw_test && /tmp/draw_test` checks it on a computer.
