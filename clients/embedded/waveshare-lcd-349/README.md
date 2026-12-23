# Waveshare ESP32-S3-Touch-LCD-3.49

An agent's device on one board: two eyes on its 640 x 172 screen, a wake phrase, two microphones and a speaker. An
ESP32-S3 with 16 MB flash and 8 MB PSRAM; no camera. For **version 2** (Rev1.1 on the circuit board, every unit shipped
since June 2026); on version 1 the backlight and reset are on other pins and the screen stays dark.

Say the wake phrase, or press BOOT, and speak. The agent's answer plays on the speaker, then the board listens 8 seconds
for a reply. The capture sign is a dot at the top of the screen: small and amber while it listens for the phrase, big
and red while it records.

| Part | Pins |
| --- | --- |
| Screen AXS15231B, QSPI | CS 9, SCLK 10, D0-D3 11-14; reset: expander pin 5 |
| Backlight | GPIO42 (low is bright), and expander pin 1 high |
| I/O expander TCA9554 (0x20) | SDA 47, SCL 48; pin 6 keeps the board on from its battery, pin 7 switches the speaker amplifier on |
| Microphones ES7210, speaker ES8311 | the same I2C; I2S MCLK 7, BCLK 15, WS 46, to the speaker 45, from the microphones 6 |

## Build and flash

Flashing replaces the factory program. Copy it first, to be able to put it back:
`esptool.py -p PORT read_flash 0 0x1000000 factory.bin` (and `write_flash 0 factory.bin`). The copy also holds any
Wi-Fi password the board was given: keep it private.

```bash
idf.py menuconfig      # Agent Device Protocol: Wi-Fi, controller, agent, microphone, speaker, wake phrase
idf.py build flash monitor
```

The settings, pairing and wake phrase model are those of the [ESP32 client](../esp32/README.md). With `ADP_DOCTOR` the
board checks itself at start: it plays a quiet tone and its own microphones must hear it.

**The device key and Wi-Fi passwords are stored without encryption** in these defaults, so that nothing permanent is
written to the chip: anyone holding the board can read them. `sdkconfig.defaults` says which lines to change for a board
that leaves the bench. Changing them erases the key, so the board must be paired again.

## Not yet

- The touch screen, motion sensor, clock, SD slot and battery level are not used.
- No echo cancellation: the wake phrase is not heard while the agent speaks. BOOT still stops it.
