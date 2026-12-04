# F013 — Expressive eyes for the toy

| Field | Value |
| --- | --- |
| Type / priority / status | Feature / P2 / in-progress |
| Owner | Unassigned |
| GitHub | none (internal record) |
| Spec | [S007](../specs/S007-display-expression.md) |
| Sources | Owner request, 2026-12-04; the toy's eyes (F008, PR #69) |
| Dependencies | S007 acceptance (the names); an eyes board that draws fast enough |

## Problem and scope

The toy's eyes follow only the board's own states. The owner wants eyes that show the emotions of the conversation, decided by the agent, with a full range of expressions and icons such as hearts.

In this repository:

- `display.expression` in the SDK (validation, the controller tool).
- The ESP32 firmware: the main board advertises the capability and passes the expression to the eyes board. The eyes board draws each name, with the device's own blinking and eye movements, based on an existing open eye library rather than new drawing code.

Not in this repository: how a controller chooses the expression from the conversation. That belongs to the controller (for AI Maestro, its own repository).

Known hardware limit: the XIAO ESP32-C5 eyes board draws about 4 frames a second, because SPI DMA never reached the displays. Smooth expressions need about 25 or more. Either find the C5 DMA fault or use a board where DMA works (for example a second XIAO ESP32-S3). This is a hypothesis about the fix, not a measured result.

## Acceptance

- [x] SDK: arguments validated, names not advertised refused; tests on a computer (`tests/display-expression.test.mjs`).
- [ ] Toy: every advertised name shown within 200 ms; back to `neutral` after `durationMs`; the local stop clears it; the listening sign stays visible.
- [ ] Toy: at least 25 frames a second during a change of expression, measured on the board.
- [ ] Video of each expression on the physical toy.

## Evidence and status history

- 2026-12-04: proposed with S007. Documentation only; no implementation.
- 2026-12-04: the owner accepted S007. SDK: `display.expression`, `checkExpression`, the grant in the local stop; reference controller: `device_express`. Tests on a computer: 4 new, full suite passes. Firmware and devices not started.
