// S014: answer audio streamed to a device as PCM frames inside /v1/secure, through the SDK hub and controller
import test from "node:test";
import assert from "node:assert/strict";
import { once } from "node:events";
import { identity, seal, open, nonce } from "../packages/sdk/index.mjs";
import { DeviceConnection, Playback } from "../packages/sdk/reverse.mjs";
import { Controller } from "../packages/sdk/controller.mjs";
import { builtinCapabilities, TALK_FORMAT, validateArguments, PLAYBACK_LIMITS } from "../packages/sdk/capabilities.mjs";

const AGENT = "assistant@acme.aimaestro.local";
async function waitFor(condition, ms = 3000) {
  const end = Date.now() + ms;
  while (!condition()) {
    if (Date.now() > end) throw new Error("Timed out");
    await new Promise((r) => setTimeout(r, 10));
  }
}
const pcm = (n, at = 0) => Buffer.from(Array.from({ length: n }, (_, i) => (i + at) % 251));

// A device app that plays speaker.stream: it takes the frames and answers {played} at the stream's end. It registers
// the stream before its first await, so frames right behind the call find it.
function fakeDevice({ owner, device, offer, streams, early }) {
  const challenges = new Set();
  let connection;
  const adapter = async (method, body) => {
    if (method === "challenge") {
      const challenge = nonce();
      challenges.add(challenge);
      return { status: 200, body: { challenge } };
    }
    const cmd = open(body, owner.key);
    if (!challenges.delete(cmd.challenge)) return { status: 403, body: { error: "invalid_request" } };
    const base = { id: cmd.id, challenge: cmd.challenge, to: owner.key };
    const answer = (fields) => ({ status: 200, body: seal({ ...base, ...fields }, device.secret) });
    if (cmd.type === "discover")
      return answer({
        type: "register",
        version: 1,
        bootId: "boot",
        revision: "r1",
        assignedAgent: AGENT,
        capabilities: ["device.health", ...(offer ? ["speaker.stream"] : [])],
        capabilityDefinitions: offer ? { "speaker.stream": builtinCapabilities["speaker.stream"] } : {},
        streams: [],
        permissions: { speaker: true },
      });
    if (cmd.capability === "speaker.stream") {
      const stream = connection.playback(cmd.id);
      const got = { id: cmd.id, chunks: [], stream };
      streams.push(got);
      if (early) {
        // A person starts talking: answer at once, as speaker.play does
        await new Promise((r) => setTimeout(r, early));
        stream.close();
        return answer({ type: "result", ok: true, value: { played: false } });
      }
      for await (const chunk of stream) got.chunks.push(chunk);
      got.reason = await stream.ended;
      return answer({ type: "result", ok: true, value: { played: got.reason === "completed" } });
    }
    return answer({ type: "result", ok: true, value: { status: "ok" } });
  };
  return { adapter, bind: (c) => (connection = c) };
}

async function setup(t, { offer = true, secure = true, early } = {}) {
  const c = new Controller(),
    owner = identity(),
    device = identity();
  c.addAgent({ address: AGENT, identity: owner });
  const hub = c.createHub({});
  hub.server.listen(0, "127.0.0.1");
  await once(hub.server, "listening");
  const origin = "http://127.0.0.1:" + hub.server.address().port;
  c.pinDevice(AGENT, { key: device.key, endpoint: { reverse: origin }, name: "kitchen" });
  const streams = [];
  const app = fakeDevice({ owner, device, offer, streams, early });
  const connection = new DeviceConnection({
    origin,
    identity: device,
    getPeer: () => ({ key: owner.key, assignedAgent: AGENT }),
    secure,
    retryMinMs: 50,
    adapter: app.adapter,
  });
  app.bind(connection);
  t.after(async () => {
    await connection.stop();
    await c.stop();
  });
  await connection.ready;
  await waitFor(() => c.inventory(AGENT).every((d) => d.verified));
  c.jump(AGENT, device.key);
  return { c, hub, connection, streams, device };
}
// Sends a raw message from the hub inside the encrypted connection, as a broken controller would
const raw = (hub, key, message) => {
  const ws = hub.connections.get(key);
  ws.send(ws.adpChannel.seal(JSON.stringify(message)));
};

test("speaker.stream is a built-in capability with the one PCM format; invoke leaves it to playStream", async () => {
  const definition = builtinCapabilities["speaker.stream"];
  assert.equal(definition.activation, "active");
  assert.doesNotThrow(() => validateArguments(definition.args, { format: TALK_FORMAT }));
  assert.throws(() => validateArguments(definition.args, { format: "audio/mpeg" }));
  assert.throws(() => validateArguments(definition.args, {}));
  const c = new Controller();
  await assert.rejects(c.invoke("a@b", "k", "speaker.stream", { format: TALK_FORMAT }), /playStream/);
});

test("a stream's PCM reaches the device in order, frames written before the call wait for it, and it answers at the end", async (t) => {
  const { c, streams, device } = await setup(t);
  const playback = c.playStream(AGENT, device.key);
  const audio = pcm(30001);  // odd chunks: a byte waits for the next write
  assert.equal(playback.write(audio.subarray(0, 7)), true);  // before the call went: queued
  assert.equal(playback.forwarded, false);
  await waitFor(() => streams.length === 1);
  playback.write(audio.subarray(7, 20001));
  await new Promise((r) => setTimeout(r, 20));
  playback.write(audio.subarray(20001));
  playback.end();
  assert.deepEqual(await playback.result, { played: true });
  const got = Buffer.concat(streams[0].chunks);
  assert.equal(got.length, 30000);  // the last odd byte never goes
  assert.ok(got.equals(audio.subarray(0, 30000)));
  assert.ok(streams[0].chunks.every((chunk) => chunk.length <= PLAYBACK_LIMITS.frameBytes && chunk.length % 2 === 0));
  assert.equal(streams[0].reason, "completed");
  assert.equal(playback.closed, true);  // answered: the hub forgot it
});

test("stop() asks for silence now: the device gets stopped and answers played:false", async (t) => {
  const { c, streams, device } = await setup(t);
  const playback = c.playStream(AGENT, device.key);
  playback.write(pcm(4000));
  await waitFor(() => streams[0]?.chunks.length);
  playback.stop();
  assert.deepEqual(await playback.result, { played: false });
  assert.equal(streams[0].reason, "stopped");
});

test("a device that answers early ignores the frames that were on their way, and the connection stays", async (t) => {
  const { c, connection, device } = await setup(t, { early: 30 });
  const playback = c.playStream(AGENT, device.key);
  const feeding = (async () => {
    while (playback.write(pcm(1000))) await new Promise((r) => setTimeout(r, 5));
  })();
  assert.deepEqual(await playback.result, { played: false });
  await feeding;
  assert.equal(connection.connected, true);
  // And the next stream works on the same connection
  const next = c.playStream(AGENT, device.key);
  next.end();
  assert.deepEqual(await next.result, { played: false });
});

test("a stream holds at most 256,000 bytes; the writer refuses more", () => {
  const sent = [];
  const playback = new Playback(nonce(), (m) => sent.push(m));
  playback.flush();
  playback.write(pcm(PLAYBACK_LIMITS.maxBytes));
  assert.throws(() => playback.write(pcm(2)), /256,000/);
  assert.equal(sent.length, PLAYBACK_LIMITS.maxBytes / PLAYBACK_LIMITS.frameBytes);
  assert.deepEqual(sent.map((m) => m.sequence), [...sent.keys()]);
  assert.equal(playback.end(), true);
  assert.equal(sent.at(-1).type, "media.end");
  assert.equal(sent.at(-1).sequence, sent.length - 1);
  assert.throws(() => playback.write(pcm(2)), /ended/);
});

for (const [name, change] of [
  ["a gap in sequence", (m) => ({ ...m, sequence: 5 })],
  ["an odd frame", (m) => ({ ...m, data: Buffer.alloc(3).toString("base64") })],
  ["a frame over 8,000 bytes", (m) => ({ ...m, data: Buffer.alloc(8002).toString("base64") })],
  ["an unknown field", (m) => ({ ...m, extra: 1 })],
  ["an unknown end reason", (m) => ({ type: "media.end", id: m.id, kind: "speaker", sequence: 0, reason: "revoked" })],
])
  test(`the device closes the connection on ${name} in the open stream`, async (t) => {
    const { c, hub, connection, streams, device } = await setup(t);
    const playback = c.playStream(AGENT, device.key);
    playback.result.catch(() => {});
    await waitFor(() => streams.length === 1);
    raw(hub, device.key, change({ type: "media.frame", id: playback.id, kind: "speaker", sequence: 0, data: pcm(2).toString("base64") }));
    await once(connection, "disconnected");
    await assert.rejects(playback.result);
  });

test("frames for a stream the device does not have are ignored", async (t) => {
  const { hub, connection, device } = await setup(t);
  raw(hub, device.key, { type: "media.frame", id: nonce(), kind: "speaker", sequence: 9, data: pcm(2).toString("base64") });
  raw(hub, device.key, { type: "media.end", id: nonce(), kind: "speaker", sequence: 0, reason: "completed" });
  await new Promise((r) => setTimeout(r, 100));
  assert.equal(connection.connected, true);
});

test("a device that does not list speaker.stream gets no stream: the controller falls back to speaker.play", async (t) => {
  const { c, device } = await setup(t, { offer: false });
  const playback = c.playStream(AGENT, device.key);
  await assert.rejects(playback.result, /not granted or available/);
  assert.equal(playback.closed, true);
});

test("no playback stream on a plain connection", async (t) => {
  const { c, device } = await setup(t, { secure: false });
  assert.throws(() => c.playStream(AGENT, device.key), /\/v1\/secure/);
});
