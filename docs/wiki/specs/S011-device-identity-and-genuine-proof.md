# S011 — What a device is, and proof that it is genuine

| Field | Value |
| --- | --- |
| Status | Accepted 2026-12-04 (owner: "It is ok, let's build it") |
| Date | 2026-12-04 |
| Owner | Unassigned |
| Work | [F014](../backlog/F014-device-identity.md); related [F008](../backlog/F008-esp32-eyes-and-ears.md) |
| Sources | Owner request, 2026-12-04: "include a unique id per device as part of a device signature in the protocol", while planning the toy as a product. Prior art: WebAuthn attestation, where an authenticator signs with a key shared by a batch of at least 100,000 devices so that the proof does not identify one device ([W3C WebAuthn Level 3, §6.5 Attestation](https://www.w3.org/TR/webauthn-3/#sctn-attestation)); Matter device attestation, a certificate per device from the maker, shown only while a device is set up (CSA Matter Core Specification, section 6.2) |

## Problem and evidence

Each device already has a unique identity, and every message from it is signed with it ([v1.md](../../../protocol/v1.md), [controller.md](../../../protocol/controller.md)):

- The device makes its own Ed25519 key pair. The public key is the device's identity. A controller keys its inventory by that key, never by a name or an address, and pins it when the owner enrolls the device.
- Every answer from the device is signed with that key and carries the controller's one-use challenge. Nobody can act as the device or replay its answers.
- A transfer or a factory reset gives the device a new key. To every controller, it is then a new device.

Three things are missing. The protocol text has no field for any of them (checked 2026-12-04):

1. **What the device is.** A controller learns what a device can do (`capabilities`), not who made it, which model it is, or which firmware it runs.
2. **Proof that it is genuine.** Any program can make a key and say that it is anything. A maker that sells a device cannot let a controller tell its product from a copy.
3. **A serial number for support,** that the owner can give when the owner wants to.

## Scope and compatibility

Included: optional fields in the signed `register` answer, a maker statement and its check, a local grant for the serial number, and what a reset changes.

Not included: a central list of makers (each controller keeps its own trusted makers), the factory process, secure boot, and the proof that a device runs the maker's firmware.

Everything is optional. A device without these fields works as today. A controller that does not know them ignores them. A controller MUST NOT refuse a device only because it has no proof, unless its operator sets that policy locally.

## Proposed behavior

### Three separate things

| Name (proposed) | What it says | Unique to one device | Changes on reset or transfer | Who sees it |
| --- | --- | --- | --- | --- |
| Device key (exists) | "I am this device, now" | Yes | Yes | The assigned controller |
| `about` | Maker, model, hardware and firmware, as the device says | No | No | The assigned controller |
| `genuine` | "A maker signed my batch" | No: one key for a batch of devices | No | The assigned controller |
| `serial` | The maker's number for this one device | Yes | No | Only when the owner turns on the local grant |

The identity that is unique and permanent (the serial number) is off by default. The identity that is unique (the device key) changes on reset and transfer. The proof of genuine hardware does not identify one device. This keeps a child's toy from being followed from one owner, network or controller to the next.

### `about`

Proposed: `register` gains `about: {maker, model, hardware?, firmware?}`. Each value is text of 1–64 characters with no control characters. These are claims by the device. A controller shows them as "says it is", unless `genuine` is verified.

### `genuine`

At the factory, the maker makes one Ed25519 key pair for a batch of devices, the **batch key**. A batch has at least 10,000 devices; the maker chooses the size. The maker's root key signs a statement for the batch (proposed):

```
{type:"maker.batch",version:1,maker,model,batchKey,notAfter}
```

`batchKey` is the batch's public key, unpadded base64url. `notAfter` is an ISO 8601 date. The batch private key is stored on each device of the batch, in storage that the device's own programs cannot read out. On a board with flash encryption and secure boot, that is encrypted flash; a secure element is better.

At each discovery, the device adds to `register`:

```
genuine: {statement, proof}
```

Both are signed packets in the protocol's own form (`{body, signature}`, the same signature domain as every other packet). `statement` is the maker's signed batch statement above. `proof` is signed with the batch key and carries `{type:"genuine",version:1,deviceKey,controllerKey,challenge}`, with the device key, the controller's key and the discovery request's one-use challenge. So a proof cannot be copied to another device, another controller or another request.

The controller verifies, in this order:

1. The statement's signature against a maker root key that its operator trusts. The operator adds trusted makers locally. There is no central list.
2. `notAfter` is not past, and the batch key is not on the operator's revoked list.
3. `proof` against `batchKey`, with this device key, this controller key and this challenge.
4. `about.maker` and `about.model` are the same as in the statement.

If every step passes, the controller can show "genuine: maker, model". If a step fails, it shows "not verified" and the reason. A failed proof is never an error of the device's other functions.

If one device's batch key leaks, every device of that batch can be copied. The maker revokes that batch. This is the cost of a proof that does not identify one device; WebAuthn accepts the same cost.

### `serial`

Proposed: `register` gains `serial` (text of 1–64 characters) only while the owner has turned on the local grant **Share serial number** on the device. It is off by default, and a transfer or reset turns it off. A controller cannot turn it on.

### Reset and transfer

A factory reset or a transfer makes a new device key, as today, and turns off the serial number grant. `about` and the batch key stay: they belong to the hardware, not to the owner.

### Limits and failure

`about` values are at most 64 characters each; `genuine` is at most 2 KiB. A larger or malformed field makes the controller ignore that field, not the device. A device without a batch key sends no `genuine`.

## Acceptance and rollout

Proposed, not measured:

- The SDK validates `about`, `genuine` and `serial`. Tests on a computer: a valid proof; a proof for another device key, another controller and another challenge; a statement from an untrusted maker; an expired and a revoked batch; `about` that does not match the statement; fields too large.
- The reference controller shows "genuine: maker, model", "says it is: maker, model" or "not verified: reason".
- The ESP32 firmware (F008) sends `about`. A test batch key, made on the owner's computer and stored on the toy, shows the full check on real hardware. Physical-device test.
- Rollout: optional fields; nothing changes for devices and controllers that do not use them. Rollback: the device stops sending them.

## Open decisions

- The smallest batch size, 10,000 here. Owner: the project owner.
- How a maker publishes revoked batches, and how a controller gets the list. It blocks a maker's first product, not the SDK.
- Whether the proof should also cover the firmware (secure boot and a signed firmware hash).
- Whether `about` should come in a first step, before `genuine`.
