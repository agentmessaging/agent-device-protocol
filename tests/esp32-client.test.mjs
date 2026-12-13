// The ESP32 client's C core, compiled for this computer, against the SDK's signing and hub.
// Needs a C compiler, pkg-config, libsodium and cJSON; skipped without them.
import test from "node:test";
import assert from "node:assert/strict";
import { once } from "node:events";
import { execFileSync, spawn } from "node:child_process";
import { createPrivateKey, sign } from "node:crypto";
import { mkdtempSync, readFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { createInterface } from "node:readline";
import WebSocket from "ws";
import { identity, call, exchange, publishActivity, seal, open, nonce, makerBatch, verifyGenuine, checkAbout } from "../packages/sdk/index.mjs";
import { ReverseHub } from "../packages/sdk/reverse.mjs";
import { secureHello, secureFinish } from "../packages/sdk/secure.mjs";
import { validateSchema, builtinCapabilities, TALK_FORMAT } from "../packages/sdk/capabilities.mjs";

const src = new URL("../clients/embedded/esp32/", import.meta.url).pathname;
let bin, skip;
try {
  bin = join(mkdtempSync(join(tmpdir(), "adp-esp32-")), "adp_host");
  const flags = execFileSync("pkg-config", ["--cflags", "--libs", "libsodium", "libcjson"], { encoding: "utf8" });
  // The firmware sets the same larger frame limit when the speaker is on (speaker.play needs about 1 MiB)
  execFileSync("cc", ["-Wall", "-Werror", "-O1", "-DADP_MAX_FRAME=1100000", "-o", bin, src + "main/adp.c", src + "main/nets.c", src + "host/adp_host.c", ...flags.trim().split(/\s+/)]);
} catch (error) {
  skip = "C toolchain, libsodium or cJSON unavailable: " + error.message.split("\n")[0];
}

// RFC 8032 section 7.1, test 1
const SEED = "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60";
const PUBLIC = "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
const AGENT = "assistant@acme.aimaestro.local";
const run = (args, input) => execFileSync(bin, args, { input, encoding: "utf8" }).trim();

test("the C core signs byte for byte like the SDK", { skip }, () => {
  const key = run(["key", SEED]);
  assert.equal(key, Buffer.from(PUBLIC, "hex").toString("base64url"));
  const secret = createPrivateKey({
    key: { kty: "OKP", crv: "Ed25519", d: Buffer.from(SEED, "hex").toString("base64url"), x: key },
    format: "jwk",
  });
  const body = { type: "result", id: "a".repeat(48), challenge: "b".repeat(48), to: key, ok: true, value: { text: "Hola, Acme ✓" } };
  const packet = JSON.parse(run(["seal", SEED], JSON.stringify(body)));
  assert.deepEqual(packet, seal(body, secret));
  assert.deepEqual(open(packet, key), body);
});

async function connect(t, { agent = AGENT, pinned = AGENT, display = true, camera = false, secure = false, isHome, speaker = false, microphone = false, listen = false, network = false, expression = false, styled = false, picture = false, onAudio, onTalk, extra = [], env = {} } = {}) {
  const owner = identity();
  const deviceKey = run(["key", SEED]);
  const hub = new ReverseHub({ identity: owner, getDevices: () => ({ [deviceKey]: { agent: pinned } }), ...(isHome ? { isHome } : {}), ...(onAudio ? { onAudio } : {}), ...(onTalk ? { onTalk } : {}) });
  hub.server.listen(0, "127.0.0.1");
  await once(hub.server, "listening");
  const origin = "http://127.0.0.1:" + hub.server.address().port;
  const child = spawn(bin, ["bridge", SEED, owner.key, agent, ...(display ? ["display"] : []), ...(camera ? ["camera"] : []), ...(secure ? ["secure"] : []), ...(speaker ? ["speaker"] : []), ...(microphone ? ["microphone"] : []), ...(listen ? ["listen"] : []), ...(network ? ["network"] : []), ...(expression ? ["expression"] : []), ...(styled ? ["styled"] : []), ...(picture ? ["picture"] : []), ...extra], { env: { ...process.env, ...env } });
  const shown = [], refused = [];
  createInterface({ input: child.stderr }).on("line", (l) => shown.push(l));
  // Stands in for the ESP32's Wi-Fi and WebSocket: one frame per line each way ("T text" or "B hex" when secure)
  const ws = new WebSocket(origin.replace("http:", "ws:") + (secure ? "/v1/secure/" : "/v1/connect/") + deviceKey);
  ws.on("message", (data, isBinary) =>
    child.stdin.write((secure ? (isBinary ? "B " + data.toString("hex") : "T " + data.toString()) : data.toString()) + "\n"),
  );
  const forward = (l) => (!secure ? l : l.startsWith("B ") ? Buffer.from(l.slice(2), "hex") : l.slice(2));
  createInterface({ input: child.stdout }).on("line", (l) =>
    l === "NOAUDIO" || l === "NOTALK" || l === "NOSTREAM" ? refused.push(l) : ws.readyState === WebSocket.OPEN && ws.send(forward(l)),
  );
  ws.on("error", () => {});
  child.on("exit", () => ws.terminate());
  t.after(async () => {
    child.kill();
    ws.terminate();
    await hub.close();
  });
  const talk = (bytes) => child.stdin.write("A " + bytes + "\n");
  const line = (l) => child.stdin.write(l + "\n");
  return { owner, deviceKey, hub, ws, shown, refused, talk, line, endpoint: { reverse: origin }, origin };
}

test("the C core connects to the SDK hub and answers discovery, health and text", { skip }, async (t) => {
  const s = await connect(t);
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  assert.equal(reg.version, 1);
  assert.equal(reg.assignedAgent, AGENT);
  assert.deepEqual(reg.capabilities, ["device.health", "display.text"]);
  assert.deepEqual(reg.streams, []);
  for (const d of Object.values(reg.capabilityDefinitions)) validateSchema(d.args);

  const health = await call(s.endpoint, s.owner, s.deviceKey, "device.health");
  assert.deepEqual(health.value, { status: "ok", platform: "host" });

  const invoke = (capability, args) =>
    exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability, ...(args ? { args } : {}) }, "result");
  assert.deepEqual((await invoke("display.text", { text: "Welcome to Acme" })).value, { shown: true });
  assert.deepEqual(s.shown, ["SHOW Welcome to Acme"]);
  assert.equal((await invoke("display.text", { text: "x".repeat(4097) })).error, "invalid_arguments");
  assert.equal((await invoke("device.health", { extra: 1 })).error, "invalid_arguments");
  assert.equal((await invoke("camera.snapshot")).error, "denied");
});

test("the C core takes the agent's activity events in order and checks them, only when the board shows them", { skip }, async (t) => {
  const s = await connect(t, { extra: ["activity"] });
  await once(s.hub, "connected");
  assert.deepEqual((await call(s.endpoint, s.owner, s.deviceKey)).events, ["activity"]);
  const send = (state, agent = AGENT, extra = {}) =>
    exchange(s.endpoint, s.owner, s.deviceKey, { type: "activity", assignedAgent: agent, state, ...extra }, "activity.ack");
  assert.equal((await publishActivity(s.endpoint, s.owner, s.deviceKey, AGENT, "working", fetch, true, "Bruce")).type, "activity.ack");
  await send("waiting");
  await send("idle", AGENT, { label: "Bruce", hearing: "this house" });
  for (const [state, agent, extra] of [["sleeping"], ["working", "other@acme.aimaestro.local"], ["working", AGENT, { label: "" }], ["working", AGENT, { color: "red" }], ["working", AGENT, { active: "yes" }]])
    await assert.rejects(send(state, agent, extra));
  assert.deepEqual(s.shown.filter((l) => l.startsWith("ACTIVITY")), ["ACTIVITY working", "ACTIVITY waiting", "ACTIVITY idle"]);

  const plain = await connect(t);
  await once(plain.hub, "connected");
  assert.equal((await call(plain.endpoint, plain.owner, plain.deviceKey)).events, undefined);
  await assert.rejects(publishActivity(plain.endpoint, plain.owner, plain.deviceKey, AGENT, "working"));
});

test("the C core offers no display unless the board has one", { skip }, async (t) => {
  const s = await connect(t, { display: false });
  await once(s.hub, "connected");
  assert.deepEqual((await call(s.endpoint, s.owner, s.deviceKey)).capabilities, ["device.health"]);
  const r = await exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability: "display.text", args: { text: "hi" } }, "result");
  assert.equal(r.error, "denied");
});

test("the C core refuses a reused challenge and requests signed by another key", { skip }, async (t) => {
  // Drives the core directly, as a controller would, without the hub's own checks in front
  const owner = identity(), deviceKey = run(["key", SEED]);
  const child = spawn(bin, ["bridge", SEED, owner.key, AGENT]);
  t.after(() => child.kill());
  const lines = createInterface({ input: child.stdout })[Symbol.asyncIterator]();
  const ask = async (frame) => {
    child.stdin.write(JSON.stringify(frame) + "\n");
    return JSON.parse((await lines.next()).value);
  };
  const proof = open(await ask({ type: "hello", challenge: "d".repeat(48) }), deviceKey);
  assert.equal(proof.type, "connect");
  child.stdin.write(JSON.stringify(seal({ type: "connected", id: proof.id, challenge: proof.challenge, to: deviceKey, deviceChallenge: proof.deviceChallenge }, owner.secret)) + "\n");
  const { challenge } = (await ask({ type: "rpc", id: "1".repeat(48), method: "challenge" })).body;
  const request = (signer) =>
    ask({ type: "rpc", id: "2".repeat(48), method: "request", body: seal({ type: "discover", id: "c".repeat(48), challenge, to: deviceKey }, signer.secret) });
  assert.equal((await request(identity())).status, 403);
  const answer = await request(owner);
  assert.equal(answer.status, 200);
  assert.equal(open(answer.body, deviceKey).type, "register");
  assert.equal((await request(owner)).status, 403);
});

test("the hub refuses the C core when it names another agent", { skip }, async (t) => {
  const s = await connect(t, { agent: "other@acme.aimaestro.local" });
  const [code, reason] = await once(s.ws, "close");
  assert.equal(code, 4003);
  assert.equal(reason.toString(), "not_owner");
});

test("the C core refuses signed bodies a JS verifier would read differently, and replayed acks", { skip }, async (t) => {
  const owner = identity(), deviceKey = run(["key", SEED]);
  const child = spawn(bin, ["bridge", SEED, owner.key, AGENT, "display"]);
  t.after(() => child.kill());
  const lines = createInterface({ input: child.stdout })[Symbol.asyncIterator]();
  const send = (frame) => child.stdin.write(JSON.stringify(frame) + "\n");
  const ask = async (frame) => {
    send(frame);
    return JSON.parse((await lines.next()).value);
  };
  // The owner's signature over exact bytes, as seal() would, but over text seal() never makes
  const raw = (text) => {
    const bytes = Buffer.from(text);
    const signature = sign(null, Buffer.concat([Buffer.from("ai-maestro-device/1\0"), bytes]), createPrivateKey(owner.secret));
    return { body: bytes.toString("base64url"), signature: signature.toString("base64url") };
  };
  const proof = open(await ask({ type: "hello", challenge: "d".repeat(48) }), deviceKey);
  const connected = seal({ type: "connected", id: proof.id, challenge: proof.challenge, to: deviceKey, deviceChallenge: proof.deviceChallenge }, owner.secret);
  send(connected);
  const challenge = async () => (await ask({ type: "rpc", id: "1".repeat(48), method: "challenge" })).body.challenge;
  const request = async (text) => ask({ type: "rpc", id: "2".repeat(48), method: "request", body: raw(text) });
  let c = await challenge();
  assert.equal((await request(JSON.stringify({ type: "discover", id: "c".repeat(48), challenge: c, to: deviceKey }) + "GARBAGE")).status, 403);
  c = await challenge();
  assert.equal((await request(JSON.stringify({ type: "discover", id: "c".repeat(48), challenge: c, to: deviceKey }) + "\n")).status, 200);
  c = await challenge();
  const twice = `{"type":"invoke","id":"${"c".repeat(48)}","challenge":"${c}","to":"${deviceKey}","capability":"display.text","args":{"text":"A"},"capability":"device.health"}`;
  assert.equal((await request(twice)).status, 403);
  // A replayed connected is not an event.ack: the device ends the connection
  send(connected);
  const [code] = await once(child, "exit");
  assert.notEqual(code, 0);
});

// S003: the encrypted home network connection in the C core

test("the C core gives the published S003 test vectors", { skip }, () => {
  const v = JSON.parse(readFileSync(new URL("./vectors/secure-v1.json", import.meta.url)));
  assert.equal(run(["x25519", v.controllerEphemeralSecret]), v.controllerEphemeral);
  assert.equal(run(["x25519", v.deviceEphemeralSecret]), v.deviceEphemeral);
  const hex = (text) => Buffer.from(text).toString("hex");
  assert.equal(run(["secure-keys", v.shared, hex(v.helloBody), hex(v.acceptBody)]), v.controllerToDevice + " " + v.deviceToController);
  assert.equal(run(["secure-seal", v.controllerToDevice], v.firstPlaintext), v.firstCiphertext);
});

test("the C core connects to the SDK hub through /v1/secure from a home network address", { skip }, async (t) => {
  const s = await connect(t, { secure: true, isHome: () => true });
  await once(s.hub, "connected");
  assert.ok(s.hub.connections.get(s.deviceKey).adpChannel, "the hub side is encrypted");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  assert.equal(reg.assignedAgent, AGENT);
  assert.deepEqual((await call(s.endpoint, s.owner, s.deviceKey, "device.health")).value, { status: "ok", platform: "host" });
  const r = await exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability: "display.text", args: { text: "Hola desde casa" } }, "result");
  assert.deepEqual(r.value, { shown: true });
  assert.deepEqual(s.shown, ["SHOW Hola desde casa"]);
});

test("the C core sends a camera snapshot through /v1/secure from a home network address", { skip }, async (t) => {
  const s = await connect(t, { secure: true, camera: true, isHome: () => true });
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  assert.ok(reg.capabilities.includes("camera.snapshot"));
  assert.equal(reg.capabilityDefinitions["camera.snapshot"].activation, "active");
  assert.equal(reg.permissions.camera, true);
  const r = await call(s.endpoint, s.owner, s.deviceKey, "camera.snapshot");
  assert.equal(r.ok, true);
  assert.equal(r.value.mime, "image/jpeg");
  const jpeg = Buffer.from(r.value.data, "base64");
  assert.equal(jpeg.length, 300 * 1024);
  assert.deepEqual([...jpeg.subarray(0, 3)], [0xff, 0xd8, 0xff]);
  const bad = await exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability: "camera.snapshot", args: { quality: 1 } }, "result");
  assert.equal(bad.error, "invalid_arguments");
});

test("the C core offers no camera without the owner's grant", { skip }, async (t) => {
  const s = await connect(t, { secure: true, isHome: () => true });
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  assert.ok(!reg.capabilities.includes("camera.snapshot"));
  const r = await exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability: "camera.snapshot" }, "result");
  assert.equal(r.error, "denied");
});

const wav = (n, magic = "RIFF") => {
  const b = Buffer.alloc(n, 7);
  b.write(magic, 0, "latin1");
  b.write("WAVE", 8, "latin1");
  return b.toString("base64");
};

test("the C core plays speaker.play through /v1/secure and checks the WAV", { skip }, async (t) => {
  const s = await connect(t, { secure: true, speaker: true, isHome: () => true });
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  assert.ok(reg.capabilities.includes("speaker.play"));
  assert.deepEqual(reg.capabilityDefinitions["speaker.play"], builtinCapabilities["speaker.play"]);
  assert.equal(reg.permissions["speaker.play"], true);
  const play = (args) => exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability: "speaker.play", args }, "result");
  assert.deepEqual((await play({ mime: "audio/wav", data: wav(300 * 1024) })).value, { played: true });
  assert.deepEqual(s.shown, ["PLAY " + 300 * 1024]);
  assert.equal((await play({ mime: "audio/wav", data: wav(1000, "RIFX") })).error, "invalid_arguments");
  assert.equal((await play({ mime: "audio/wav", data: wav(384 * 1024 + 3) })).error, "invalid_arguments");
  assert.equal((await play({ mime: "audio/mpeg", data: wav(1000) })).error, "invalid_arguments");
  assert.equal((await play({ mime: "audio/wav", data: wav(1000), volume: 1 })).error, "invalid_arguments");
  assert.equal((await play({ mime: "audio/wav", data: wav(1000) + "\n" })).error, "invalid_arguments");
  assert.equal(s.shown.length, 1);
});

test("the C core offers display.expression with every name and passes it on (S007)", { skip }, async (t) => {
  const s = await connect(t, { secure: true, expression: true, isHome: () => true });
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  assert.ok(reg.capabilities.includes("display.expression"));
  const { icon, ...rest } = reg.capabilityDefinitions["display.expression"].args.properties;
  assert.deepEqual(icon, { type: "string", maxLength: 32, enum: ["🍕", "❤️"] });
  assert.deepEqual({ ...reg.capabilityDefinitions["display.expression"], args: { ...reg.capabilityDefinitions["display.expression"].args, properties: { ...rest, icon: { type: "string", maxLength: 32 } } } },
    builtinCapabilities["display.expression"]);  // S009: the animation list is the protocol's whole list
  assert.equal(reg.permissions["display.expression"], true);
  const express = (args) => exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability: "display.expression", args }, "result");
  assert.deepEqual((await express({ expression: "love", durationMs: 3000 })).value, { shown: true });
  assert.deepEqual((await express({ expression: "wink", intensity: 0.5, durationMs: 0, look: "left" })).value, { shown: true });
  assert.deepEqual((await express({ expression: "excited", icon: "🍕" })).value, { shown: true });
  assert.deepEqual((await express({ expression: "love", icon: "❤️", animation: "pulse" })).value, { shown: true });
  for (const bad of [{}, { expression: "furious" }, { expression: "happy", intensity: 2 }, { expression: "happy", durationMs: 1.5 },
    { expression: "happy", look: "behind" }, { expression: "happy", picture: "x" }, { expression: "happy", icon: "🍔" }, { expression: "happy", icon: 1 }, { expression: "happy", animation: "spin" }])
    assert.equal((await express(bad)).error, "invalid_arguments", JSON.stringify(bad));
  assert.deepEqual(s.shown, ["EXPR love 100 3000 - - -", "EXPR wink 50 0 left - -", "EXPR excited 100 4000 - 🍕 -", "EXPR love 100 4000 - ❤️ pulse"]);
});

test("the C core offers display.text styles and its own bound, and passes the style on (S008)", { skip }, async (t) => {
  const s = await connect(t, { secure: true, display: false, styled: true, isHome: () => true });
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  const def = reg.capabilityDefinitions["display.text"];
  assert.doesNotThrow(() => validateSchema(def.args));
  assert.deepEqual(def.args.properties.style.enum, ["fit", "ticker", "number"]);
  assert.equal(def.args.properties.text.maxLength, 200);
  assert.deepEqual(def.args.required, ["text"]);
  assert.deepEqual(def.args.properties.animation.enum, ["none", "pulse", "bounce", "fade", "shake", "float", "rise"]);
  const show = (args) => exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability: "display.text", args }, "result");
  assert.deepEqual((await show({ text: "33%", style: "number", durationMs: 2000 })).value, { shown: true });
  assert.deepEqual((await show({ text: "WHAT!!" })).value, { shown: true });
  assert.deepEqual((await show({ text: "OMG", animation: "bounce" })).value, { shown: true });
  for (const bad of [{ text: "x".repeat(201) }, { text: "hi", style: "marquee" }, { text: "hi", durationMs: -1 }, { text: "hi", font: "x" }, { text: "hi", animation: "spin" }])
    assert.equal((await show(bad)).error, "invalid_arguments", JSON.stringify(bad));
  assert.deepEqual(s.shown, ["TEXT number 2000 - 33%", "TEXT fit 4000 - WHAT!!", "TEXT fit 4000 bounce OMG"]);
});

test("the C core shows JPEG pictures for a while and plays MJPEG clips (S010)", { skip }, async (t) => {
  const s = await connect(t, { secure: true, display: false, picture: true, isHome: () => true });
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  const img = reg.capabilityDefinitions["display.image"], vid = reg.capabilityDefinitions["display.video"];
  assert.deepEqual(img.args.properties.mime.enum, ["image/jpeg"]);  // a face that decodes JPEG only
  assert.deepEqual(vid, builtinCapabilities["display.video"]);
  assert.deepEqual(Object.keys(img.args.properties).sort(), Object.keys(builtinCapabilities["display.image"].args.properties).sort());
  assert.equal(reg.permissions["display.video"], true);
  // An APP0 segment hiding FFD9, then a scan; the same pictures as tests/pictures-video.test.mjs
  const pic = (n) => Buffer.from([0xff, 0xd8, 0xff, 0xe0, 0x00, 0x06, 0xff, 0xd9, n, 0, 0xff, 0xda, 0x00, 0x04, 1, 2, 0x12, 0xff, 0x00, n, 0xff, 0xd9]);
  const b64 = (...p) => Buffer.concat(p).toString("base64");
  const invoke = (capability, args) => exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability, args }, "result");
  assert.deepEqual((await invoke("display.image", { mime: "image/jpeg", data: b64(pic(1)) })).value, { shown: true });
  assert.deepEqual((await invoke("display.image", { mime: "image/jpeg", data: b64(pic(2)), durationMs: 0, animation: "float" })).value, { shown: true });
  assert.deepEqual((await invoke("display.video", { mime: "video/x-motion-jpeg", data: b64(pic(1), pic(2), pic(3)), fps: 12, loop: true })).value, { shown: true });
  for (const [c, bad] of [
    ["display.image", { mime: "image/png", data: b64(pic(1)) }],
    ["display.image", { mime: "image/jpeg", data: Buffer.from("not a picture").toString("base64") }],
    ["display.image", { mime: "image/jpeg", data: b64(pic(1)), animation: "spin" }],
    ["display.video", { mime: "video/x-motion-jpeg", data: b64(pic(1), Buffer.from([1, 2])), fps: 12 }],
    ["display.video", { mime: "video/x-motion-jpeg", data: b64(pic(1)), fps: 31 }],
    ["display.video", { mime: "video/x-motion-jpeg", data: b64(pic(1)) }],
  ])
    assert.equal((await invoke(c, bad)).error, "invalid_arguments", JSON.stringify(bad));
  assert.deepEqual(s.shown, ["JPEG 4000 - 22", "JPEG 0 float 22", "VIDEO 12 loop 3 pictures"]);
});

test("the C core stores Wi-Fi networks through /v1/secure and never answers with a password (S005)", { skip }, async (t) => {
  const s = await connect(t, { secure: true, network: true, isHome: () => true });
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  for (const c of ["network.add", "network.remove", "network.list"]) {
    assert.ok(reg.capabilities.includes(c));
    assert.deepEqual(reg.capabilityDefinitions[c], builtinCapabilities[c]);
  }
  assert.equal(reg.permissions.network, true);
  const net = (capability, args) => exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability, args }, "result");
  for (let i = 1; i <= 8; i++) assert.deepEqual((await net("network.add", { ssid: "Net " + i, password: "secret-" + i })).value, { stored: true, count: i });
  // A 9th replaces the one used least recently: the first
  assert.deepEqual((await net("network.add", { ssid: "Hotel", password: "hotel-pass" })).value, { stored: true, count: 8 });
  const list = await net("network.list", {});
  assert.equal(list.value.networks.length, 8);
  assert.ok(!list.value.networks.some((n) => n.ssid === "Net 1"));
  assert.ok(list.value.networks.some((n) => n.ssid === "Hotel"));
  assert.ok(!JSON.stringify(list).includes("secret-") && !JSON.stringify(list).includes("hotel-pass"));
  assert.equal(list.value.setupCode, "TEST-CODE");  // S005: the owner's controller may read it, encrypted only
  assert.deepEqual((await net("network.remove", { ssid: "Hotel" })).value, { removed: true, count: 7 });
  assert.deepEqual((await net("network.remove", { ssid: "Hotel" })).value, { removed: false, count: 7 });
  assert.equal((await net("network.add", { ssid: "", password: "x" })).error, "invalid_arguments");
  assert.equal((await net("network.add", { ssid: "A", password: "p".repeat(64) })).error, "invalid_arguments");
  assert.equal((await net("network.add", { ssid: "A" })).error, "invalid_arguments");
  assert.equal((await net("network.list", { all: true })).error, "invalid_arguments");
});

test("the C core offers no network capabilities over a plain connection", { skip }, async (t) => {
  const s = await connect(t, { network: true });
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  assert.ok(!reg.capabilities.includes("network.add"));
  assert.equal(reg.permissions.network, undefined);
});

test("the C core sends what a person said as a signed audio event", { skip }, async (t) => {
  const heard = [];
  let arrived;
  const s = await connect(t, { secure: true, microphone: true, isHome: () => true, onAudio: (key, audio, from) => { heard.push([key, audio, from]); arrived?.(); } });
  await once(s.hub, "connected");
  assert.equal((await call(s.endpoint, s.owner, s.deviceKey)).permissions.microphone, true);
  const next = () => new Promise((r) => (arrived = r));
  let wait = next();
  s.talk("64044 wake_phrase");
  await wait;
  assert.equal(heard[0][0], s.deviceKey);
  assert.deepEqual(heard[0][2], { openedBy: "wake_phrase" });  // S013
  assert.equal(heard[0][1].length, 64044);
  assert.equal(heard[0][1].toString("latin1", 0, 4), "RIFF");
  // After the acknowledgement the hub issues a fresh challenge, so the person can talk again
  await new Promise((r) => setTimeout(r, 100));
  wait = next();
  s.talk(640 * 1024);
  await wait;
  assert.equal(heard[1][1].length, 640 * 1024);
  assert.deepEqual(heard[1][2], {});  // no opener given: the field is left out
  await new Promise((r) => setTimeout(r, 100));
  s.talk(640 * 1024 + 1);
  await new Promise((r) => setTimeout(r, 100));
  assert.deepEqual(s.refused, ["NOAUDIO"]);
  assert.equal(heard.length, 2);
});

test("the C core registers the listen grant and its wake phrase only with the microphone grant", { skip }, async (t) => {
  const a = await connect(t, { secure: true, microphone: true, listen: true, isHome: () => true });
  await once(a.hub, "connected");
  const listed = await call(a.endpoint, a.owner, a.deviceKey);
  assert.equal(listed.permissions.listen, true);
  assert.equal(listed.permissions.microphone, true);
  assert.equal(listed.wakePhrase, "hey bruce");
  const b = await connect(t, { secure: true, listen: true, isHome: () => true });
  await once(b.hub, "connected");
  const none = await call(b.endpoint, b.owner, b.deviceKey);
  assert.equal(none.permissions.listen, undefined);
  assert.equal(none.wakePhrase, undefined);
});

test("the C core sends no audio without the microphone grant or over a plain connection", { skip }, async (t) => {
  const a = await connect(t, { secure: true, isHome: () => true });
  await once(a.hub, "connected");
  assert.equal((await call(a.endpoint, a.owner, a.deviceKey)).permissions.microphone, undefined);
  a.talk(1000);
  const b = await connect(t, { microphone: true });
  await once(b.hub, "connected");
  b.talk(1000);
  await new Promise((r) => setTimeout(r, 200));
  assert.deepEqual(a.refused, ["NOAUDIO"]);
  assert.deepEqual(b.refused, ["NOAUDIO"]);
});

test("the hub refuses the C core on /v1/secure when it names another agent", { skip }, async (t) => {
  const s = await connect(t, { secure: true, agent: "other@acme.aimaestro.local" });
  const [code, reason] = await once(s.ws, "close");
  assert.equal(code, 4003);
  assert.equal(reason.toString(), "not_owner");
});

/** Drives the core's secure mode directly, as a controller would */
function secureDevice(t, owner = identity()) {
  const child = spawn(bin, ["bridge", SEED, owner.key, AGENT, "secure"]);
  t.after(() => child.kill());
  const lines = createInterface({ input: child.stdout })[Symbol.asyncIterator]();
  const exited = once(child, "exit");
  return { child, owner, deviceKey: run(["key", SEED]), next: async () => (await lines.next()).value, send: (l) => child.stdin.write(l + "\n"), exited };
}

async function established(t) {
  const d = secureDevice(t);
  const { packet, state } = secureHello(d.owner.secret, d.deviceKey);
  d.send("T " + JSON.stringify(packet));
  const accept = await d.next();
  assert.ok(accept.startsWith("T "), "the accept is a text message");
  const channel = secureFinish(state, JSON.parse(accept.slice(2)), { deviceKey: d.deviceKey, controllerKey: d.owner.key, assignedAgent: AGENT });
  const sealed = (frame) => "B " + channel.seal(JSON.stringify(frame)).toString("hex");
  return { ...d, channel, sealed };
}

test("the C core answers the profile inside the encrypted connection", { skip }, async (t) => {
  const d = await established(t);
  d.send(d.sealed({ type: "hello", challenge: "d".repeat(48) }));
  const reply = await d.next();
  assert.ok(reply.startsWith("B "), "answers are binary");
  const proof = open(JSON.parse(d.channel.open(Buffer.from(reply.slice(2), "hex"), true)), d.deviceKey);
  assert.equal(proof.type, "connect");
  assert.equal(proof.assignedAgent, AGENT);
});

test("the C core refuses a hello signed by another key, a hello for another device, and a binary hello", { skip }, async (t) => {
  for (const make of [
    (d) => "T " + JSON.stringify(secureHello(identity().secret, d.deviceKey).packet),
    (d) => "T " + JSON.stringify(secureHello(d.owner.secret, identity().key).packet),
    (d) => "B " + Buffer.from(JSON.stringify(secureHello(d.owner.secret, d.deviceKey).packet)).toString("hex"),
    (d) => "T " + JSON.stringify({ type: "hello", challenge: "d".repeat(48) }),
  ]) {
    const d = secureDevice(t);
    d.send(make(d));
    const [code] = await d.exited;
    assert.notEqual(code, 0);
  }
});

test("the C core closes on a changed, replayed or plain message after the key exchange", { skip }, async (t) => {
  for (const attack of ["change", "replay", "plain", "skip"]) {
    const d = await established(t);
    const good = d.sealed({ type: "hello", challenge: "d".repeat(48) });
    if (attack === "change") d.send(good.slice(0, -1) + (good.endsWith("0") ? "1" : "0"));
    else if (attack === "replay") {
      d.send(good);
      await d.next();
      d.send(good);
    } else if (attack === "plain") d.send("T " + JSON.stringify({ type: "hello", challenge: "d".repeat(48) }));
    else {
      d.channel.seal("{}"); // a message the device never sees: the counters no longer match
      d.send(d.sealed({ type: "hello", challenge: "d".repeat(48) }));
    }
    const [code] = await d.exited;
    assert.notEqual(code, 0, attack);
  }
});

test("S011: the C core says what it is, proves it is genuine for this request, and shares the serial only when granted", { skip }, async (t) => {
  const maker = identity();
  const batchSeed = "11".repeat(32);
  const batchKey = run(["key", batchSeed]);
  const statement = makerBatch(maker.secret, { maker: "Acme", model: "Bear 1", batchKey, notAfter: new Date(Date.now() + 86400000).toISOString() });
  const s = await connect(t, { extra: ["about", "batch=" + batchSeed, "serial"], env: { ADP_BATCH_STATEMENT: JSON.stringify(statement) } });
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  assert.deepEqual(checkAbout(reg.about), { maker: "Acme", model: "Bear 1", hardware: "rev B", firmware: "1.2.0" });
  assert.equal(reg.serial, "SN-0001");
  const check = (r, challenge = r.challenge) => verifyGenuine(r.genuine, { deviceKey: s.deviceKey, controllerKey: s.owner.key, challenge, about: checkAbout(r.about), makers: [{ name: "Acme", key: maker.key }] });
  assert.deepEqual(check(reg), { state: "genuine", maker: "Acme", model: "Bear 1" });
  // A proof from one request does not pass for the next one
  const next = await call(s.endpoint, s.owner, s.deviceKey);
  assert.equal(check(reg, next.challenge).state, "not-verified");
  assert.equal(check(next).state, "genuine");
});

test("S011: without them, the C core sends no about, genuine or serial", { skip }, async (t) => {
  const s = await connect(t);
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  assert.equal(reg.about, undefined);
  assert.equal(reg.genuine, undefined);
  assert.equal(reg.serial, undefined);
});

async function until(condition) {
  const end = Date.now() + 3000;
  while (!condition()) {
    if (Date.now() > end) throw new Error("Timed out");
    await new Promise((r) => setTimeout(r, 10));
  }
}

test("S012: the C core streams a talk to the SDK hub once the controller turns it on, and honours media.stop", { skip }, async (t) => {
  const talks = [];
  const s = await connect(t, { secure: true, microphone: true, isHome: () => true, extra: ["stream"], onTalk: (_key, talk) => talks.push(talk) });
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  assert.ok(reg.capabilities.includes("audio.stream"));
  assert.deepEqual(reg.capabilityDefinitions["audio.stream"], builtinCapabilities["audio.stream"]);
  const setTalk = (args) => exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability: "audio.stream", args }, "result");
  // Off until the controller turns it on
  s.line("S");
  await until(() => s.refused.length === 1);
  assert.equal((await setTalk({ enabled: true })).error, "invalid_arguments");
  assert.equal((await setTalk({ enabled: true, format: "audio/opus" })).error, "invalid_arguments");
  assert.deepEqual((await setTalk({ enabled: true, format: TALK_FORMAT })).value, { enabled: true, format: TALK_FORMAT });
  await until(() => s.shown.includes("TALKON 1"));

  for (const l of ["S follow_up", "F 3200", "F 3200", "F 100", "E completed"]) s.line(l);
  await until(() => talks.length === 1);
  assert.equal(talks[0].openedBy, "follow_up");  // S013
  const first = await talks[0].ended;
  assert.equal(first.reason, "completed");
  assert.equal(first.pcm.length, 6500);
  assert.equal(first.pcm[3199], 3199 % 256);
  // The core refuses what the hub would refuse: an odd frame, one too large, an unknown reason, no open talk
  for (const l of ["F 3", "F 3202", "E done", "F 2"]) s.line(l);
  await until(() => s.refused.length === 5);

  // The controller stops the next talk: the core marks it, the board ends it as stopped
  await new Promise((r) => setTimeout(r, 100));  // the ack's fresh event challenge
  s.line("S");
  s.line("F 3200");
  await until(() => talks.length === 2 && talks[1].bytes === 3200);
  await new Promise((r) => setTimeout(r, 100));  // the ack's fresh event challenge
  s.talk(1000);  // no whole clip while a talk is open
  await until(() => s.refused.length === 6);
  talks[1].stop();
  await until(() => s.shown.includes("TALKSTOP"));
  s.line("E stopped");
  assert.equal((await talks[1].ended).reason, "stopped");

  assert.deepEqual((await setTalk({ enabled: false })).value, { enabled: false });
  await until(() => s.shown.includes("TALKON 0"));
  await new Promise((r) => setTimeout(r, 100));
  s.line("S");
  await until(() => s.refused.length === 7);
  assert.equal(talks.length, 2);
});

test("S012: the C core offers audio.stream only with the microphone grant, on /v1/secure, when the board streams", { skip }, async (t) => {
  for (const options of [
    { secure: true, isHome: () => true, extra: ["stream"] },
    { secure: true, microphone: true, isHome: () => true },
    { microphone: true, extra: ["stream"] },
  ]) {
    const s = await connect(t, options);
    await once(s.hub, "connected");
    assert.ok(!(await call(s.endpoint, s.owner, s.deviceKey)).capabilities.includes("audio.stream"));
  }
  // And the hub refuses to turn it on over a plain connection, whatever the device says
  const plain = await connect(t, { microphone: true, extra: ["stream"] });
  await once(plain.hub, "connected");
  await assert.rejects(
    exchange(plain.endpoint, plain.owner, plain.deviceKey, { type: "invoke", capability: "audio.stream", args: { enabled: true, format: TALK_FORMAT } }, "result"),
    /403/,
  );
});

test("S014: the C core plays a stream from the SDK hub, answers it at the end, and keeps its limits", { skip }, async (t) => {
  const s = await connect(t, { secure: true, speaker: true, isHome: () => true, extra: ["playstream"] });
  await once(s.hub, "connected");
  const reg = await call(s.endpoint, s.owner, s.deviceKey);
  assert.ok(reg.capabilities.includes("speaker.stream"));
  assert.deepEqual(reg.capabilityDefinitions["speaker.stream"], builtinCapabilities["speaker.stream"]);
  assert.equal(reg.permissions["speaker.stream"], true);
  const open = (args = { format: TALK_FORMAT }) => {
    const id = nonce();
    const playback = s.hub.playback(s.deviceKey, id);
    const result = exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability: "speaker.stream", args }, "result", fetch, id);
    result.catch(() => {});
    return Object.assign(playback, { result });
  };
  const lines = (prefix) => s.shown.filter((l) => l.startsWith(prefix));
  const pcm = (n) => Buffer.from(Array.from({ length: n }, (_, i) => i % 251));
  const sum = (b) => b.reduce((a, x) => a + x, 0);

  // Frames written before the call went wait for it; an odd last byte never goes
  const a = open();
  const audio = pcm(10001);
  a.write(audio);
  a.end();
  await until(() => s.shown.includes("SEND"));
  assert.deepEqual(lines("SOPEN"), ["SOPEN 0"]);
  assert.deepEqual(lines("SPCM"), [`SPCM 8000 ${sum(audio.subarray(0, 8000))}`, `SPCM 2000 ${sum(audio.subarray(8000, 10000))}`]);
  // The answer waits until the board says the stream played
  const raced = await Promise.race([a.result, new Promise((r) => setTimeout(() => r("waiting"), 100))]);
  assert.equal(raced, "waiting");
  s.line("P 1");
  assert.deepEqual((await a.result).value, { played: true });

  // While a stream receives: speaker.play is denied, and so is another stream; two may be pending at most
  const b = open();
  await until(() => lines("SOPEN").length === 2);
  const wav = Buffer.alloc(64);
  wav.write("RIFF", 0, "latin1");
  wav.write("WAVE", 8, "latin1");
  const play = await exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability: "speaker.play", args: { mime: "audio/wav", data: wav.toString("base64") } }, "result");
  assert.equal(play.error, "denied");
  assert.equal((await open().result).error, "denied");
  b.end();
  // Ended but not answered yet: still denied, or the board's wait for it would hold the task that answers it
  await until(() => s.shown.includes("SEND"));
  const later = await exchange(s.endpoint, s.owner, s.deviceKey, { type: "invoke", capability: "speaker.play", args: { mime: "audio/wav", data: wav.toString("base64") } }, "result");
  assert.equal(later.error, "denied");
  const c = open();
  await until(() => lines("SOPEN").length === 3);
  assert.equal((await open().result).error, "denied");  // two pending
  c.stop();
  await until(() => s.shown.includes("SSTOP"));
  s.line("P 1");
  s.line("P 0");
  assert.deepEqual((await b.result).value, { played: true });
  assert.deepEqual((await c.result).value, { played: false });
  s.line("P 1");
  await until(() => s.refused.includes("NOSTREAM"));

  // A person talking: played:false at once, frames on their way are ignored, the connection stays
  s.line("K");
  const d = open();
  d.write(pcm(4000));
  assert.deepEqual((await d.result).value, { played: false });
  s.line("K");
  assert.equal((await open({ format: "audio/mpeg" }).result).error, "invalid_arguments");

  // A gap in the open stream's sequence closes the connection
  const e = open();
  await until(() => lines("SOPEN").length === 5);
  const ws = s.hub.connections.get(s.deviceKey);
  ws.send(ws.adpChannel.seal(JSON.stringify({ type: "media.frame", id: e.id, kind: "speaker", sequence: 3, data: "AAA=" })));
  await once(s.hub, "disconnected");
  await assert.rejects(e.result);
});

test("S014: the C core offers speaker.stream only with the speaker, on /v1/secure, when the board streams", { skip }, async (t) => {
  for (const options of [
    { secure: true, isHome: () => true, extra: ["playstream"] },
    { secure: true, speaker: true, isHome: () => true },
    { speaker: true, extra: ["playstream"] },
  ]) {
    const s = await connect(t, options);
    await once(s.hub, "connected");
    assert.ok(!(await call(s.endpoint, s.owner, s.deviceKey)).capabilities.includes("speaker.stream"));
  }
});
