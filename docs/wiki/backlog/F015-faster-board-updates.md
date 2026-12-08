# F015 — Faster firmware updates for the toy boards

| Field | Value |
| --- | --- |
| Type / priority / status | Feature / P3 / proposed |
| Owner | Unassigned |
| GitHub | none (internal record) |
| Spec | none yet (debug builds only; a protocol update command would need a spec first) |
| Sources | Owner request, 2026-12-06: "why deploy to those boards take longer than deploy to aws ec2?" |
| Dependencies | none |

## Problem and scope

An update to the toy takes minutes and needs the owner's hands:

- The S3 main board polls an HTTP folder every 30 s for a new image (`board_debug.c`, `ADP_DOCTOR` builds only) and writes the whole image (bootloader, partition table and app).
- The C5 eyes board has no Wi-Fi update at all: it needs a USB cable from the Mac, and opening its USB port restarts it.
- Each board has its own build and copy steps.

In this repository (debug builds first):

1. App-only images: send and write only the app partition, not the full flash image.
2. Push instead of poll: the controller tells the board an image is ready (a debug console or UDP command), so the update starts at once instead of within 30 s.
3. The eyes board updated through the main board: the S3 sends the C5 image over the existing UART link (or the C5 gets Wi-Fi OTA), so no cable is needed.
4. One script per board that builds, publishes and confirms the running version (the `about.firmware` value).

A protocol-level update command (outside debug builds) is not in this item: it needs a spec first (protocol first, no invented wire formats).

## Acceptance

- A one-line change reaches the S3 in under 1 minute from build to running, with no cable.
- The C5 updates without a USB cable.
- The script reports the version each board runs after the update.
