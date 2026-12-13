# F017 — Say what opened a talk

| Field | Value |
| --- | --- |
| Type / priority / status | Feature / P2 / ready |
| Owner | Unassigned |
| GitHub | none (internal record) |
| Spec | [S013](../specs/S013-what-opened-a-talk.md) (accepted) |
| Sources | Owner decision, 2026-12-13: a talk opened by the wake phrase may skip the controller's check that the words are for the agent |
| Dependencies | S004 (wake phrase and follow-up window); S012 (`audio.start`) |

## Problem and scope

The controller's check that a talk is for the agent holds the first answer audio for 0.8 to 2.7 s. The device consumes the wake phrase, so the controller cannot tell a talk the person opened on purpose from one recorded in the follow-up window. S013 adds an optional `openedBy` to `audio` and `audio.start`.

In this repository: the SDK (`ReverseHub`, `Controller`, `DeviceConnection`, types, docs), the ESP32 firmware and tests. What the controller does with the value is in the controller's own repository.

## Acceptance

- [x] S013 accepted by the owner (2026-12-13).
- [ ] SDK checks of S013 pass on a computer.
- [ ] The ESP32 client sends the field from the real path, on the whole clip and on the stream; the firmware builds.
- [ ] Physical test on the toy, after the controller uses the field.

## Evidence and status history

- 2026-12-13: S013 written and accepted. Documentation only; no implementation.
