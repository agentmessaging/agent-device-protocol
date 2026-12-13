# Device protocol knowledge index

Updated: 2026-12-04. Proposed work below is **not implemented** by these documents.

## Start here

- [Backlog](backlog/index.md): ordered work, status and dependencies.
- [Wiki schema](SCHEMA.md): source preservation, IDs, maintenance and closure rules.
- [Change log](log.md): dated documentation history.
- [D001 — Local avatar rendering and bounded display resources](decisions/D001-local-avatar-rendering.md): proposed architecture and reliability prerequisite.

## Specifications

- [S001 — Portable agent avatars](specs/S001-portable-agent-avatars.md): package, state transport, ownership, device adaptation and rollout; proposed.
- [S002 — Kiosk memory and lifecycle reliability](specs/S002-kiosk-memory-lifecycle.md): issue #20 investigation, bounded resources and soak acceptance; proposed.
- [S003 — Encrypted home network connection](specs/S003-encrypted-home-network-connection.md): signed X25519 key exchange and encrypted messages for boards that cannot run Tailscale; implemented in the SDK, ESP32 pending.
- [S004 — Listening for a wake phrase](specs/S004-wake-phrase-listening.md): a local listening state with its own grant and sign, so a person can say the agent's name instead of pressing a button; proposed.
- [S005 — Wi-Fi networks for a device that travels](specs/S005-device-networks.md): `network.add`, `network.remove` and `network.list` with a local grant, and a Bluetooth setup mode for the owner's phone; proposed.
- [S006 — Connecting through a public relay](specs/S006-public-relay.md): `wss://` with S003 inside, and a separate relay listener that never gives loopback trust; proposed.
- [S007 — Expressions on a device's face](specs/S007-display-expression.md): `display.expression` with a fixed list of names, a duration and a look direction; the device draws them and keeps its own signs first; accepted, SDK implemented.
- [S008 — Text styles on a device's face](specs/S008-display-text-styles.md): `display.text` with optional `style` (fit, ticker, number) and `durationMs` for a device that lists them; accepted, SDK implemented.
- [S009 — Animation of what a face shows](specs/S009-face-animation.md): optional `animation` (none, pulse, bounce, fade, shake, float, rise) on `display.expression` and `display.text`, from the device's list; accepted, SDK implemented.
- [S010 — Pictures and video on a device's face](specs/S010-pictures-and-video-on-a-face.md): `display.image` for a while on a face, and `display.video`, a short MJPEG clip; accepted, SDK implemented.
- [S011 — What a device is, and proof that it is genuine](specs/S011-device-identity-and-genuine-proof.md): optional `about`, a batch-key proof of genuine hardware that does not identify one device, and a serial number the owner can share; accepted, implemented in the SDK, reference controller and ESP32.
- [S012 — Streaming what a person says while they talk](specs/S012-streamed-talk.md): capability `audio.stream`, a signed `audio.start` and `media.frame`/`media.end` inside `/v1/secure`, end of turn by streaming speech-to-text with the device as backstop, barge-in by button and failure cases; accepted, implemented in the SDK and ESP32 client, physical test pending.
- [S013 — What opened a talk](specs/S013-what-opened-a-talk.md): optional `openedBy` (`wake_phrase`, `talk_button`, `follow_up`) on `audio` and `audio.start`, a device claim that lets a controller skip its addressee check for a talk the person opened on purpose; accepted, implemented in the SDK and ESP32 client, physical test pending.
- [S014 — Streamed playback](specs/S014-streamed-playback.md): capability `speaker.stream`, answer audio as PCM `media.frame`s inside `/v1/secure`, played after a 250 ms buffer; the signed result `{played}` at the end; proposed, implemented in the SDK and ESP32 client, physical test pending.

## Work items

- [B001 — Kiosk memory growth](backlog/B001-kiosk-memory-growth.md): P1, ready for investigation; GitHub #20 remains open.
- [F001 — Avatar package and validation](backlog/F001-avatar-package.md): P2, proposed.
- [F002 — Avatar state and handoff](backlog/F002-avatar-state-handoff.md): P2, proposed.
- [F003 — Browser avatar renderer](backlog/F003-browser-avatar-renderer.md): P2, proposed; depends on B001, F001 and F002.
- [F004 — Additional display platforms](backlog/F004-platform-renderers.md): P3, proposed; later per-platform work.
- [F005 — Kiosk redesign](backlog/F005-kiosk-redesign.md): P2, in progress; built and simulated, physical acceptance pending.
- [F006 — ESP32 client](backlog/F006-esp32-client.md): P3, in progress; protocol core tested on a computer, board untested.
- [F007 — Encrypted home network connection](backlog/F007-encrypted-home-network-connection.md): P2, done; S003 in the SDK, tested on a computer.
- [F008 — ESP32-S3 eyes and ears](backlog/F008-esp32-eyes-and-ears.md): P2, proposed; camera, talk control and speaker on a XIAO ESP32-S3 Sense; depends on F007.
- [F009 — Wake phrase listening](backlog/F009-wake-phrase-listening.md): P2, proposed; "Hey Bruce" and "Hey Lola" models, the board and the kiosk; depends on S004 and F008.
- [F013 — Expressive eyes for the toy](backlog/F013-expressive-eyes.md): P2, in progress; the conversation's emotions on the toy's eyes, decided by the agent; depends on S007 and a faster eyes board.
- [F014 — What a device is, and proof that it is genuine](backlog/F014-device-identity.md): P3, done; checked on the physical toy.
- [F016 — Stream what a person says while they talk](backlog/F016-streamed-talk.md): P2, in progress (SDK and ESP32 done, physical test pending); depends on S003, S004 and F008.
- [F017 — Say what opened a talk](backlog/F017-what-opened-a-talk.md): P2, in progress (SDK and ESP32 done, physical test pending); depends on S004 and S012.
- [F018 — Play the answer while it is made](backlog/F018-streamed-playback.md): P2, in progress (SDK and ESP32 done, physical test pending); depends on S003, S012 and F008.

## Sources

- [Issue #20 snapshot](raw/2026-11-06-issue-20.md): reporter's measurements and unconfirmed hypotheses.
- [User request notes](raw/2026-11-06-avatar-planning-request.md): requested portable avatar experience and documentation-only scope.
- [Reference notes](raw/2026-11-06-reference-notes.md): Karpathy wiki pattern and Muse local rendering, with primary links.
- [Code observations](raw/2026-11-06-display-code-observations.md): current display lifecycle at `c07c0e9`; static observations, not a leak diagnosis.

## Existing contracts and guides

- [Protocol v1](../../protocol/v1.md), [controller role](../../protocol/controller.md), [typed capabilities](../../protocol/capabilities.md), [outbound transport](../../protocol/reverse.md).
- [Controller SDK](../controller-sdk.md), [MacBook setup](../omarchy.md), [update/testing steps](../testing-upgrade.md), [agent tools](../agent-tools.md).
- [Integration notes](../integration.md), [historical Muse gap audit](../muse-gap-audit.md).

## Templates

- [Backlog item](templates/backlog-item.md).
- [Specification](templates/spec.md).
