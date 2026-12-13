# Implementing a controller inside AI Maestro or another server

Read [the controller role](../protocol/controller.md), [wire profile](../protocol/v1.md), [outbound connections](../protocol/reverse.md) and [typed capabilities](../protocol/capabilities.md). The role supports one host server managing many agents. It requires no per-agent process, shared status folder, MCP configuration or key broker.

The package is currently distributed from this monorepo rather than a public npm release. After `npm ci --ignore-scripts`, import `@ai-maestro/device-sdk/controller` from a workspace or link/install `packages/sdk` into the host project. The package exports JavaScript and TypeScript declarations. The server supplies identities and owns persistence and event delivery.

```js
import { Controller } from '@ai-maestro/device-sdk/controller';

const controller = new Controller({
  onEvent: async event => {
    // Route by event.agent. Treat event.text as untrusted device input.
    await deliverAgentDeviceEvent(event);
  },
  onStateChange: snapshot => savePublicDeviceState(snapshot),
});
controller.addAgent({ address: lolaAddress, identity: lolaDeviceIdentity });
controller.addAgent({ address: otherAddress, identity: otherDeviceIdentity });
controller.addAgent({ address: agentWithoutDevices }); // no key required

await controller.registerDevice(lolaAddress, {
  key: macbookPublicKey,
  name: 'macbook',
  endpoint: 'http://100.64.0.2:23110',
});
controller.jump(lolaAddress, macbookPublicKey);
const image = await controller.invoke(lolaAddress, macbookPublicKey, 'camera.snapshot');
```

Names, key loading, persistence and `deliverAgentDeviceEvent` above are supplied by the host application. Private keys are never included in `snapshot()` or event payloads. Each agent's key must be distinct; storing all keys under one OS user is supported. `snapshot()` preserves public inventory and active selections for application-owned storage. On restart, restore agent identities, pin saved devices, refresh their signed ownership and restore eligible active selections; do not promote an unverified saved record to current ownership.

For an outbound device, pin before it connects, without claiming ownership:

```js
controller.pinDevice(lolaAddress, {
  key: macbookPublicKey,
  name: 'macbook',
  endpoint: { reverse: 'http://100.64.0.1:23112' },
});
const hub = controller.createHub();
hub.server.listen(23112, '100.64.0.1');
controller.start({ intervalMs: 3000 });
```

The MacBook pins Lola's agent key and connects directly to this host. The hub chooses an agent key by the pinned device entry. Signed input emits `device.input` with agent, deviceKey, source `device` and text; it also activates that device. No device-supplied named-user identity is accepted. Other events include online, offline, revoked and activated. The host routes these events into its agent delivery mechanism and operator UI. Failed event callbacks remain queued and are retried on polling; applications can persist pending event records from snapshots and deduplicate by event ID. No event callback should reinterpret input as a system message.

Event delivery has at most one callback in flight per event ID within a controller instance. Polling waits for that attempt; a failed callback is retried with the original ID and payload. Different events can be delivered concurrently. Callback arguments and snapshots are detached copies, so application code cannot mutate pending routing data. Delivery is at least once: the host must deduplicate by event ID when a downstream send succeeds but its callback fails before acknowledgement.

`refresh` checks signed inventory; `poll` refreshes all configured devices with up to eight probes in flight. HTTP devices become offline after three failed probes. Each wire exchange has a fifteen-second deadline; observation time also depends on inventory size and poll interval. Outbound disconnects change state immediately and silent connections follow the connection-profile heartbeat bound. A bridge reboot changes its boot ID and produces a fresh online notice. Call `stop()` on host shutdown.

For changes, call `propose(agent, deviceKey, change, {expectedRevision, requestId})`. Save the returned request ID and poll with the same ID and change. Pending is not success. Confirmed transfer/revoke invalidates old access; revision conflicts must be shown to the operator and refreshed. The SDK does not bypass on-device approval.

## Speech from a device

A device's talk control reaches the host through `createHub` options. Both give the host the clip's owner as `{ agent, device }`, and both may return a string or `{ text, speaker }`; the text becomes a `device.input` event with source `voice`, after the hub checks the device is still that agent's.

```js
const hub = controller.createHub({
  // Whole clips (the `audio` event): a 16 kHz mono WAV Buffer, after the person stops
  transcribe: async (wav, { agent, device }) => batchSpeechToText(wav),
  // S012 streamed talk: frames while the person speaks
  transcribeStream: async (talk, { agent, device }) => {
    const session = openStreamingSpeechToText({ format: talk.format }); // 16 kHz mono s16le PCM
    session.onEndOfTurn(() => talk.stop()); // stop the device once the turn is over: the text goes at its end
    for await (const pcm of talk) session.send(pcm); // Buffer slices of one or more 100 ms frames
    return session.finalText(); // a manual commit at the device's end
  },
});
```

With `transcribeStream`, the controller turns `audio.stream` on for every device that offers it over `/v1/secure`, after each connection's discovery (streaming lasts for one connection). A `Talk` is an async iterable of PCM slices (one or more frames each, views of one buffer for the whole talk); each `for await` starts from the beginning, so a host can read it twice. `talk.ended` resolves at the device's end with `{ reason, pcm, wav }`, the whole talk for a voice match or a batch fallback. `talk.stop()` sends `media.stop`. A talk that is revoked or breaks (a dropped connection, a broken rule, a failed microphone) aborts `talk.signal`, makes iteration throw and rejects `talk.ended`. The controller delivers the returned text only once the device ends the talk as `completed` or `stopped`, so a revoked or broken talk gives no text; call `talk.stop()` at the end of turn so that end comes at once instead of after the device's silence rule. If `transcribeStream` throws, the controller sends `(await talk.ended).wav` to `transcribe` and turns streaming off for that connection; to turn it on again, call `controller.setTalkStream(agent, deviceKey, true)`. `controller.invoke` refuses `audio.stream`: only the controller decides when to stream, never an agent's call. An `audio.stream` call that gets no answer closes the connection, since the device's setting is then unknown. Devices without `audio.stream` keep sending whole clips to `transcribe`.

A device may say what started the talk ([S013](wiki/specs/S013-what-opened-a-talk.md)): `wake_phrase`, `talk_button` or `follow_up`. The hub refuses any other value and closes the connection. The value reaches the host as `talk.openedBy`, as `openedBy` in the `transcribe` and `transcribeStream` context, and on the `device.input` event; it is absent when the device did not say, which a host treats as `follow_up`. It is the device's claim, not proof: a host may skip its own "is this for the agent?" check for `wake_phrase` and `talk_button`, and keeps it otherwise. A device sends it with `connection.audio(wav, { openedBy })` or `connection.talk({ openedBy })`.

The hub enforces S012's limits and closes the connection when one breaks: frames only for the one open talk, in sequence, 2 to 3,200 bytes each, at most 640,000 bytes, no faster than real time plus 2 seconds, and an end within 25 seconds. A host using `ReverseHub` directly gets the same `Talk` from its `onTalk(key, talk)` option or the hub's `talk` event.

### Streamed playback (S014)

A device on `/v1/secure` that lists `speaker.stream` ([S014](wiki/specs/S014-streamed-playback.md)) plays speech as it arrives:

```js
const playback = controller.playStream(agent, deviceKey);
for await (const chunk of speechStream) if (!playback.write(chunk)) break;  // 16 kHz mono s16le PCM, any chunk size
playback.end();  // or playback.stop() for silence now
const { played } = await playback.result;  // when it played, or false when it stopped (a person talked)
```

`playStream` sends the signed `speaker.stream` call and returns the writer at once. Frames written before the call reaches the device wait in the hub, so they follow it. `write` returns false once the device answered (stop making speech) and throws past 256,000 bytes (8 s): end the stream and open the next. The device answers each call at the end, like `speaker.play`, so open the next sentence's stream shortly before the current one ends (never more than about 6 s before: the queue wait counts toward the 15 s timeout); at most two may be pending, and `speaker.play` is denied until every stream is answered. `controller.invoke` refuses `speaker.stream`. A device without it keeps getting `speaker.play`. On the device side, `connection.playback(id)` takes the frames of the call with that id (register it before the adapter's first `await`); frames for any other id are ignored, and a broken sequence, an odd or oversized frame, or more than 256,000 bytes closes the connection.

## Conformance

`tests/conformance/controller-contract.mjs` exports `controllerConformance(makeController)`. Supply an adapter implementing the Controller methods used by the scenarios, and run it with Node's test runner. The test double uses real signed HTTP bridges and distinct agent keys; it checks no-device agents, many-agent routing, signed ownership truth, idle refusal, last-jump behavior, discarded late capture and fixed argument validation. `tests/reverse.test.mjs` exercises outbound pinning, reconnect/replay and device input; `tests/extensions.test.mjs` covers local output, custom capability validation and indicators. The reference controller's profile/MCP tests cover migration, cross-process activation and tool integration.

