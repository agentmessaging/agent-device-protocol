# F018 — Play the answer while it is made

| Field | Value |
| --- | --- |
| Type / priority / status | Feature / P2 / in-progress |
| Owner | Unassigned |
| GitHub | none (internal record) |
| Spec | [S014](../specs/S014-streamed-playback.md) (proposed) |
| Sources | Owner request, 2026-12-13 ("do the streaming improve"); toy timings of that day: end of speech to first sound 2.1 to 2.4 s, of which 1.0 to 1.4 s is making, sending and starting the first sentence's audio |
| Dependencies | S003 (the stream runs only inside `/v1/secure`); S012 (the talk rules it keeps); F008 (the board) |

## Problem and scope

A controller makes the speech for a whole sentence, sends it as one `speaker.play` WAV, and the device plays it after the whole WAV arrived. S014 proposes `speaker.stream`: PCM frames inside the encrypted connection, played as they arrive after a 250 ms buffer.

In this repository: the SDK (`ReverseHub`, `Controller`, `DeviceConnection`, `exchange`), the ESP32 firmware, tests and, after the physical test, `protocol/capabilities.md` and `protocol/reverse.md`. The controller's use of a streaming text-to-speech service is in the controller's own repository.

## Acceptance

- [x] SDK checks of S014 pass on a computer, including old/new compatibility both ways (`tests/streamed-playback.test.mjs`).
- [x] The ESP32 core passes the same checks against the SDK hub (`tests/esp32-client.test.mjs`); the firmware builds for the XIAO ESP32-S3 Sense.
- [ ] Physical test plan of S014 on the toy.
- [ ] Protocol documents updated.

## Evidence and status history

- 2026-12-13: S014 written. Documentation only; no implementation.
- 2026-12-13: implemented in the SDK (`speaker.stream` built-in, `Controller.playStream`, `ReverseHub.playback`, `Playback`, `DeviceConnection.playback`, `exchange(..., id)`) and the ESP32 client (`ADP_STREAM_PLAY`: a 576,000-byte PSRAM ring, a speaker task with the 250 ms start threshold, underrun hold and 5 s stall stop; the core answers each call signed when the board finished it). The WebSocket task now waits for the session task instead of dropping a message. Simulated only: SDK tests, the host-compiled ESP32 core against the SDK hub, and an ESP-IDF 5.5 build for the XIAO ESP32-S3 Sense with microphone, wake phrase, streamed talk, streamed playback and speaker on. Not yet run on a board.
