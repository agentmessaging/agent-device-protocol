# F014 — What a device is, and proof that it is genuine

| Field | Value |
| --- | --- |
| Type / priority / status | Feature / P3 / done |
| Owner | Unassigned |
| GitHub | none (internal record) |
| Spec | [S011](../specs/S011-device-identity-and-genuine-proof.md) |
| Sources | Owner request, 2026-12-04 |
| Dependencies | S011 acceptance; F008 firmware for the device part |

## Problem and scope

The owner wants each device to have a unique identity as part of its signature, for the toy as a product. The device key already is that identity and signs every answer. Missing: what the device is (`about`), proof that it is genuine hardware (`genuine`, a key shared by a batch), and a serial number the owner can choose to share (`serial`).

In this repository: the SDK checks, the reference controller's display of the result, and the ESP32 firmware's `about` and a test batch key. Not here: a maker's factory process.

## Acceptance

- [x] SDK: the checks in S011, with tests on a computer.
- [x] Reference controller: shows genuine, says it is, or not verified with the reason.
- [x] Toy: sends `about`; a test batch key passes the full check. Reset keeping `about` and the batch key follows from where they live (build settings, not the device key's storage); not run on the toy.

## Evidence and status history

- 2026-12-04: proposed with S011. Documentation only; no implementation.
- 2026-12-05: implemented (PR #87). AI Maestro 0.107.65 on max-lola read the physical toy as `genuine: Agent Device Protocol, Reference toy`, with hardware and firmware, using a test maker key made on the owner's computer. The test batch seed is in the firmware build, which is for the bench only.
