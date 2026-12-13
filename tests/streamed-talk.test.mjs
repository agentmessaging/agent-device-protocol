// S012: a talk streamed as PCM frames inside /v1/secure, through the SDK hub and controller
import test from "node:test";
import assert from "node:assert/strict";
import { once } from "node:events";
import { identity, seal, open, nonce, exchange } from "../packages/sdk/index.mjs";
import v8 from "node:v8";
import vm from "node:vm";
import { DeviceConnection, TALK_LIMITS, Talk } from "../packages/sdk/reverse.mjs";
import { Controller } from "../packages/sdk/controller.mjs";
import { builtinCapabilities, TALK_FORMAT, validateArguments, checkTalkStream } from "../packages/sdk/capabilities.mjs";

const AGENT = "assistant@acme.aimaestro.local";
async function waitFor(condition, ms = 3000) {
  const end = Date.now() + ms;
  while (!condition()) {
    if (Date.now() > end) throw new Error("Timed out");
    await new Promise((r) => setTimeout(r, 10));
  }
}
const wav = () => {
  const w = Buffer.alloc(64);
  w.write("RIFF", 0, "latin1");
  w.write("WAVE", 8, "latin1");
  return w;
};

// A device that answers discovery and audio.stream itself: the SDK has no device app that streams
function fakeDevice({ owner, device, offer, setFormat, hang }) {
  const challenges = new Set();
  return async (method, body) => {
    if (method === "challenge") {
      const challenge = nonce();
      challenges.add(challenge);
      return { status: 200, body: { challenge } };
    }
    const cmd = open(body, owner.key);
    if (!challenges.delete(cmd.challenge)) return { status: 403, body: { error: "invalid_request" } };
    const base = { id: cmd.id, challenge: cmd.challenge, to: owner.key };
    if (cmd.type === "discover")
      return {
        status: 200,
        body: seal(
          {
            ...base,
            type: "register",
            version: 1,
            bootId: nonce(),
            revision: nonce(),
            assignedAgent: AGENT,
            capabilities: ["device.health", ...(offer ? ["audio.stream"] : [])],
            capabilityDefinitions: offer ? { "audio.stream": builtinCapabilities["audio.stream"] } : {},
            streams: [],
            permissions: { microphone: true },
          },
          device.secret,
        ),
      };
    let value = { status: "ok" };
    if (cmd.capability === "audio.stream") {
      if (hang?.()) return new Promise(() => {});
      setFormat(cmd.args.enabled ? cmd.args.format : null);
      value = cmd.args.enabled ? { enabled: true, format: cmd.args.format } : { enabled: false };
    }
    return { status: 200, body: seal({ ...base, type: "result", ok: true, value }, device.secret) };
  };
}

async function setup(t, { offer = true, secure = true, transcribeStream, transcribe = () => "whole clip", hang } = {}) {
  const events = [],
    failures = [];
  const c = new Controller({ onEvent: (e) => events.push(e) }),
    owner = identity(),
    device = identity();
  c.addAgent({ address: AGENT, identity: owner });
  const hub = c.createHub({ transcribe, ...(transcribeStream ? { transcribeStream } : {}) });
  hub.on("talkFailed", (_key, error) => failures.push(error));
  const talks = [];
  hub.on("talk", (_key, talk) => talks.push(talk));
  hub.server.listen(0, "127.0.0.1");
  await once(hub.server, "listening");
  const origin = "http://127.0.0.1:" + hub.server.address().port;
  c.pinDevice(AGENT, { key: device.key, endpoint: { reverse: origin }, name: "kitchen" });
  const peer = { key: owner.key, assignedAgent: AGENT };
  const connection = new DeviceConnection({
    origin,
    identity: device,
    getPeer: () => peer,
    secure,
    retryMinMs: 50,
    adapter: fakeDevice({ owner, device, offer, hang, setFormat: (f) => connection.setTalkFormat(f) }),
  });
  t.after(async () => {
    await connection.stop();
    await c.stop();
  });
  await connection.ready;
  await waitFor(() => c.inventory(AGENT).every((d) => d.verified));
  await waitFor(() => connection.eventChallenge);
  return { c, hub, connection, events, failures, talks, device, owner, origin };
}
const pcm = (n, at = 0) => Buffer.from(Array.from({ length: n }, (_, i) => (i + at) % 256));
const inputs = (events) => events.filter((e) => e.type === "device.input");
// Sends a raw message inside the encrypted connection, as a broken device would
const raw = (connection, message) => connection.socket.send(connection.socket.adpChannel.seal(JSON.stringify(message)));

test("audio.stream is a built-in capability: a boolean, and the one PCM format", () => {
  const args = builtinCapabilities["audio.stream"].args;
  assert.equal(builtinCapabilities["audio.stream"].activation, "any");
  assert.doesNotThrow(() => validateArguments(args, { enabled: true, format: TALK_FORMAT }));
  assert.doesNotThrow(() => validateArguments(args, { enabled: false }));
  assert.throws(() => validateArguments(args, { enabled: true, format: "audio/opus" }));
  assert.throws(() => validateArguments(args, { format: TALK_FORMAT }));
  assert.throws(() => checkTalkStream({ enabled: true }));
});

test("a talk of 320,000 two-byte frames stays in one buffer, and its size is a counter", async () => {
  v8.setFlagsFromString("--expose-gc");
  const collect = vm.runInNewContext("gc");
  const gc = () => (collect(), collect());
  gc();
  const before = process.memoryUsage();
  const talk = new Talk({ id: nonce(), format: TALK_FORMAT, device: "d", stop: () => {} });
  for (let i = 0; i < 320000; i++) talk.push(Buffer.from([i & 255, 1]));
  gc();
  const after = process.memoryUsage();
  const grew = after.heapUsed + after.arrayBuffers - before.heapUsed - before.arrayBuffers;
  assert.ok(grew < 1.2e6, `grew ${grew} bytes`);
  const started = performance.now();
  for (let i = 0; i < 100000; i++) assert.equal(talk.bytes, 640000);
  assert.ok(performance.now() - started < 200);
  talk.finish("completed");
  // Still readable from the start, by any number of readers
  for (let r = 0; r < 2; r++) {
    const slices = [];
    for await (const slice of talk) slices.push(slice);
    assert.equal(Buffer.concat(slices).length, 640000);
    assert.equal(slices[0][2], 1);
  }
  assert.equal((await talk.ended).pcm.length, 640000);
});

test("the controller turns streaming on over /v1/secure, and the host hears the frames as they arrive", async (t) => {
  const heardFrames = [];
  let release;
  const gate = new Promise((r) => (release = r));
  const s = await setup(t, {
    transcribeStream: async (talk, context) => {
      assert.equal(context.agent, AGENT);
      assert.equal(talk.format, TALK_FORMAT);
      // A read yields everything that arrived since the last one, so count bytes, not slices
      for await (const slice of talk) {
        heardFrames.push(slice);
        if (Buffer.concat(heardFrames).length >= 6400) release();
      }
      return { text: " hello from the stream " };
    },
  });
  await waitFor(() => s.connection.talkFormat === TALK_FORMAT);
  const talk = s.connection.talk();
  talk.frame(pcm(3200));
  talk.frame(pcm(3200, 7));
  // The host has both frames while the device still records
  await gate;
  assert.equal(inputs(s.events).length, 0);
  talk.frame(pcm(100, 3));
  talk.end();
  await talk.accepted;
  await waitFor(() => inputs(s.events).length === 1);
  assert.equal(inputs(s.events)[0].text, "hello from the stream");
  assert.equal(inputs(s.events)[0].source, "voice");
  assert.deepEqual(Buffer.concat(heardFrames), Buffer.concat([pcm(3200), pcm(3200, 7), pcm(100, 3)]));
  // The whole clip is kept too, for a fallback or a voice match
  const { reason, pcm: whole, wav: clip } = await s.talks[0].ended;
  assert.equal(reason, "completed");
  assert.equal(whole.length, 6500);
  assert.equal(clip.length, 6544);
  assert.equal(clip.toString("latin1", 0, 4), "RIFF");
  assert.equal(clip.readUInt32LE(24), 16000);
  // The next talk can follow: the hub issued a fresh challenge with the ack
  await waitFor(() => s.connection.eventChallenge);
  const again = s.connection.talk();
  again.frame(pcm(2));
  again.end();
  await waitFor(() => inputs(s.events).length === 2);
});

test("the host stops a talk; the device ends it as stopped", async (t) => {
  let heard;
  const s = await setup(t, {
    transcribeStream: async (talk) => {
      for await (const _ of talk) {
        talk.stop();
        talk.stop(); // once is enough
      }
      heard = (await talk.ended).reason;
      return "stopped there";
    },
  });
  await waitFor(() => s.connection.talkFormat);
  const talk = s.connection.talk();
  const stop = once(talk, "stop");
  talk.frame(pcm(3200));
  await stop;
  talk.end("stopped");
  await waitFor(() => inputs(s.events).length === 1);
  assert.equal(heard, "stopped");
  s.talks[0].stop(); // after the end: ignored
});

test("a failing streaming service falls back to the whole clip and turns streaming off", async (t) => {
  const clips = [];
  const s = await setup(t, {
    transcribeStream: async () => {
      throw new Error("service down");
    },
    transcribe: (audio) => {
      clips.push(audio);
      return "heard as a clip";
    },
  });
  await waitFor(() => s.connection.talkFormat);
  const talk = s.connection.talk();
  talk.frame(pcm(3200));
  talk.end();
  await waitFor(() => inputs(s.events).length === 1);
  assert.equal(inputs(s.events)[0].text, "heard as a clip");
  assert.equal(clips[0].length, 44 + 3200);
  await waitFor(() => s.connection.talkFormat === null);
  // The device goes back to whole clips
  await waitFor(() => s.connection.eventChallenge);
  await s.connection.audio(wav());
  await waitFor(() => inputs(s.events).length === 2);
});

test("a dropped connection during a talk gives the controller no text", async (t) => {
  let aborted;
  const s = await setup(t, {
    transcribeStream: async (talk) => {
      talk.signal.addEventListener("abort", () => (aborted = talk.signal.reason.reason));
      for await (const _ of talk);
      return "half a sentence";
    },
  });
  await waitFor(() => s.connection.talkFormat);
  const talk = s.connection.talk();
  const closed = once(talk, "close");
  talk.frame(pcm(3200));
  await waitFor(() => s.talks[0]?.bytes === 3200);
  s.connection.socket.terminate();
  await closed;
  await assert.rejects(s.talks[0].ended, /disconnected/);
  await waitFor(() => aborted === "disconnected");
  await new Promise((r) => setTimeout(r, 100));
  assert.equal(inputs(s.events).length, 0);
  // Streaming starts off on the new connection until the controller turns it on again
  await waitFor(() => s.connection.connected && s.connection.talkFormat === TALK_FORMAT);
});

test("a revoked talk or a failed microphone is discarded", async (t) => {
  const s = await setup(t, { transcribeStream: async (talk) => (await talk.ended, "never") });
  await waitFor(() => s.connection.talkFormat);
  for (const [i, reason] of ["revoked", "hardware_unavailable"].entries()) {
    await waitFor(() => s.connection.eventChallenge);
    const talk = s.connection.talk();
    talk.frame(pcm(3200));
    talk.end(reason);
    await waitFor(() => s.talks.length === i + 1 && s.talks.at(-1).signal.aborted);
    assert.equal(s.talks.at(-1).signal.reason.reason, reason);
  }
  await new Promise((r) => setTimeout(r, 100));
  assert.equal(inputs(s.events).length, 0);
});

test("no streaming over a plain connection", async (t) => {
  const s = await setup(t, { secure: false, transcribeStream: async () => "never" });
  await new Promise((r) => setTimeout(r, 200));
  assert.equal(s.connection.talkFormat, null);
  assert.throws(() => s.connection.setTalkFormat(TALK_FORMAT), /secure/);
  await assert.rejects(s.c.setTalkStream(AGENT, s.device.key, true), /403/);
  assert.throws(() => s.connection.talk(), /off/);
});

test("an old device and a new controller exchange whole clips", async (t) => {
  const s = await setup(t, { offer: false, transcribeStream: async () => "never" });
  await new Promise((r) => setTimeout(r, 200));
  assert.equal(s.connection.talkFormat, null);
  await s.connection.audio(wav());
  await waitFor(() => inputs(s.events).length === 1);
  assert.equal(inputs(s.events)[0].text, "whole clip");
});

test("a new device and a controller that cannot hear a stream exchange whole clips", async (t) => {
  const s = await setup(t, {});
  await new Promise((r) => setTimeout(r, 200));
  assert.equal(s.connection.talkFormat, null);
  assert.throws(() => s.connection.talk(), /off/);
  await s.connection.audio(wav());
  await waitFor(() => inputs(s.events).length === 1);
});

test("with streaming on, a device may still send one talk as a whole clip", async (t) => {
  const s = await setup(t, { transcribeStream: async () => "never" });
  await waitFor(() => s.connection.talkFormat);
  await s.connection.audio(wav());
  await waitFor(() => inputs(s.events).length === 1);
  assert.equal(inputs(s.events)[0].text, "whole clip");
});

// Each broken rule closes the connection
async function breaks(t, act, { off = false } = {}) {
  const s = await setup(t, off ? {} : { transcribeStream: async (talk) => (await talk.ended, "never") });
  if (!off) await waitFor(() => s.connection.talkFormat);
  const closed = once(s.connection, "disconnected");
  await act(s);
  await closed;
  await new Promise((r) => setTimeout(r, 50));
  assert.equal(inputs(s.events).length, 0);
  return s;
}

test("a frame with no open talk closes the connection", async (t) => {
  await breaks(t, (s) => raw(s.connection, { type: "media.frame", id: nonce(), kind: "microphone", sequence: 0, data: pcm(4).toString("base64") }));
});

test("a frame for another talk, or out of sequence, closes the connection", async (t) => {
  await breaks(t, (s) => {
    const talk = s.connection.talk();
    talk.frame(pcm(4));
    raw(s.connection, { type: "media.frame", id: talk.id, kind: "microphone", sequence: 2, data: pcm(4).toString("base64") });
  });
  await breaks(t, (s) => {
    s.connection.talk();
    raw(s.connection, { type: "media.frame", id: nonce(), kind: "microphone", sequence: 0, data: pcm(4).toString("base64") });
  });
});

test("a frame of an odd size, too large, or with extra fields closes the connection", async (t) => {
  for (const frame of [
    { data: pcm(3).toString("base64") },
    { data: pcm(3202).toString("base64") },
    { data: pcm(4).toString("base64") + "\n" },
    { data: pcm(4).toString("base64"), level: 1 },
  ])
    await breaks(t, (s) => {
      const talk = s.connection.talk();
      raw(s.connection, { type: "media.frame", id: talk.id, kind: "microphone", sequence: 0, ...frame });
    });
});

test("an end with the wrong count or reason closes the connection", async (t) => {
  for (const end of [{ sequence: 2, reason: "completed" }, { sequence: 1, reason: "done" }])
    await breaks(t, (s) => {
      const talk = s.connection.talk();
      talk.frame(pcm(4));
      raw(s.connection, { type: "media.end", id: talk.id, kind: "microphone", ...end });
    });
});

test("a second talk, or a whole clip, while one is open closes the connection", async (t) => {
  await breaks(t, async (s) => {
    const first = s.connection.talk();
    await first.accepted;
    await waitFor(() => s.connection.eventChallenge);
    s.connection.openTalk = null; // a broken device forgets its open talk
    s.connection.talk();
  });
  await breaks(t, async (s) => {
    await s.connection.talk().accepted;
    await waitFor(() => s.connection.eventChallenge);
    s.connection.openTalk = null;
    await s.connection.audio(wav()).catch(() => {});
  });
});

test("audio.start while streaming is off closes the connection", async (t) => {
  await breaks(t, (s) => {
    s.connection.talkFormat = TALK_FORMAT; // the device claims it, the controller turned it off
    s.connection.talk();
  }, { off: true });
});

test("audio faster than real time plus 2 seconds closes the connection", async (t) => {
  await breaks(t, (s) => {
    const talk = s.connection.talk();
    for (let i = 0; i < 21; i++) talk.frame(pcm(3200)); // 2.1 s at once
  });
});

test("more than 20 seconds of audio closes the connection", async (t) => {
  const now = Date.now;
  t.after(() => (Date.now = now));
  await breaks(t, (s) => {
    const talk = s.connection.talk();
    Date.now = () => now() + 19000; // as if 19 s had passed: the rate allows it, the total does not
    try {
      for (let i = 0; i < 201; i++) talk.frame(pcm(3200));
    } catch {} // the hub closed the connection on the way
  });
});

test("a talk that does not end in time closes the connection", async (t) => {
  const max = TALK_LIMITS.maxMs;
  TALK_LIMITS.maxMs = 200;
  t.after(() => (TALK_LIMITS.maxMs = max));
  await breaks(t, (s) => s.connection.talk().frame(pcm(4)));
});

test("an agent's call cannot switch streaming; only the controller can", async (t) => {
  const s = await setup(t, { transcribeStream: async () => "never" });
  await waitFor(() => s.connection.talkFormat);
  await assert.rejects(s.c.invoke(AGENT, s.device.key, "audio.stream", { enabled: false }), /set by the controller/);
  assert.equal(s.connection.talkFormat, TALK_FORMAT);
  await s.c.setTalkStream(AGENT, s.device.key, false);
  assert.equal(s.connection.talkFormat, null);
});

test("an audio.stream call that gets no answer closes the connection", async (t) => {
  let hang = false;
  const s = await setup(t, { hang: () => hang });
  hang = true;
  const closed = once(s.connection, "disconnected");
  const fetcher = (url, options) => fetch(url, { ...options, signal: AbortSignal.timeout(200) });
  await assert.rejects(
    exchange({ reverse: s.origin }, s.owner, s.device.key, { type: "invoke", capability: "audio.stream", args: { enabled: true, format: TALK_FORMAT } }, "result", fetcher),
  );
  await closed;
});

test("text heard before the device's end waits for it: a talk revoked at the end gives none", async (t) => {
  const s = await setup(t, { transcribeStream: async () => "said too early" });
  await waitFor(() => s.connection.talkFormat);
  const talk = s.connection.talk();
  talk.frame(pcm(3200));
  await new Promise((r) => setTimeout(r, 100));  // transcribeStream has returned by now
  assert.equal(inputs(s.events).length, 0);
  talk.end("revoked");
  await new Promise((r) => setTimeout(r, 100));
  assert.equal(inputs(s.events).length, 0);
});

// S013: what opened a talk
test("openedBy reaches the host on a stream: the Talk, the context and device.input", async (t) => {
  const seen = [];
  const s = await setup(t, {
    transcribeStream: async (talk, context) => {
      seen.push([talk.openedBy, context.openedBy]);
      await talk.ended;
      return "opened by the phrase";
    },
  });
  await waitFor(() => s.connection.talkFormat);
  const talk = s.connection.talk({ openedBy: "wake_phrase" });
  talk.frame(pcm(3200));
  talk.end();
  await waitFor(() => inputs(s.events).length === 1);
  assert.deepEqual(seen, [["wake_phrase", "wake_phrase"]]);
  assert.equal(inputs(s.events)[0].openedBy, "wake_phrase");
  // Without it, nothing is added: the host treats the talk as follow_up
  await waitFor(() => s.connection.eventChallenge);
  const plain = s.connection.talk();
  plain.frame(pcm(2));
  plain.end();
  await waitFor(() => inputs(s.events).length === 2);
  assert.deepEqual(seen[1], [undefined, undefined]);
  assert.equal("openedBy" in inputs(s.events)[1], false);
});

test("openedBy reaches the host on a whole clip", async (t) => {
  const contexts = [];
  const s = await setup(t, { offer: false, transcribe: (_audio, context) => (contexts.push(context), "a clip") });
  await s.connection.audio(wav(), { openedBy: "talk_button" });
  await waitFor(() => inputs(s.events).length === 1);
  assert.equal(contexts[0].openedBy, "talk_button");
  assert.equal(inputs(s.events)[0].openedBy, "talk_button");
  await waitFor(() => s.connection.eventChallenge);
  await s.connection.audio(wav(), { openedBy: "follow_up" });
  await waitFor(() => inputs(s.events).length === 2);
  assert.equal(inputs(s.events)[1].openedBy, "follow_up");
});

test("an openedBy outside the list is refused by the device side and closes the hub's connection", async (t) => {
  const s = await setup(t, { offer: false });
  await assert.rejects(s.connection.audio(wav(), { openedBy: "loud" }), /openedBy/);
  assert.throws(() => s.connection.talk({ openedBy: "loud" }), /openedBy/);
  // A device that signs it anyway
  const closed = once(s.connection, "disconnected");
  s.connection.sendEvent("audio", { data: wav().toString("base64"), openedBy: "loud" }).catch(() => {});
  await closed;
  assert.equal(inputs(s.events).length, 0);
});
