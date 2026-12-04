// S010: pictures on a face for a while, and short MJPEG clips
import test from "node:test";
import assert from "node:assert/strict";
import { builtinCapabilities, validateArguments, checkImage, videoBytes, PLAIN_IMAGE } from "../packages/sdk/capabilities.mjs";
import { executeTool } from "../apps/controller/tools.mjs";

// A picture with an APP0 segment that hides an FFD9, a scan header, and entropy data with a stuffed FF00
const picture = (n) => Buffer.from([0xff, 0xd8, 0xff, 0xe0, 0x00, 0x06, 0xff, 0xd9, n, 0, 0xff, 0xda, 0x00, 0x04, 1, 2, 0x12, 0xff, 0x00, n, 0xff, 0xd9]);
const clip = (...pics) => Buffer.concat(pics).toString("base64");

test("the definitions: an image's duration is optional, a clip needs its pictures and a rate", () => {
  assert.deepEqual(builtinCapabilities["display.image"].args.required, ["mime", "data"]);
  assert.deepEqual(builtinCapabilities["display.video"].args.required, ["mime", "data", "fps"]);
  const v = builtinCapabilities["display.video"].args;
  assert.doesNotThrow(() => validateArguments(v, { mime: "video/x-motion-jpeg", data: clip(picture(1)), fps: 12, loop: true }));
  assert.throws(() => validateArguments(v, { mime: "video/mp4", data: "AA==", fps: 12 }));
  assert.throws(() => validateArguments(v, { mime: "video/x-motion-jpeg", data: "AA==", fps: 60 }));
});

test("a clip is JPEG pictures one after another, and an FFD9 inside a segment does not end one", () => {
  const { frames } = videoBytes({ data: clip(picture(1), picture(2), picture(3)) });
  assert.equal(frames.length, 3);
  assert.deepEqual(frames[1], [22, 44]);
  for (const bad of [Buffer.from("not a video"), Buffer.concat([picture(1), Buffer.from([1, 2])]), picture(1).subarray(0, 12)])
    assert.throws(() => videoBytes({ data: bad.toString("base64") }), /Invalid/);
  assert.throws(() => videoBytes({ data: clip(picture(1)) + "\n" }), /encoding/);
  assert.throws(() => videoBytes({ data: Buffer.alloc(1048577, 0).toString("base64") }), /size/);
});

test("an image's duration goes only to a face that lists it", () => {
  assert.throws(() => checkImage(PLAIN_IMAGE, { mime: "image/jpeg", data: "x", durationMs: 3000 }), /not offered/);
  assert.doesNotThrow(() => checkImage(builtinCapabilities["display.image"], { mime: "image/jpeg", data: "x", durationMs: 3000 }));
  assert.doesNotThrow(() => checkImage(undefined, { mime: "image/jpeg", data: "x", durationMs: 3000 }));
});

test("device_play_video sends an MJPEG clip and refuses a broken one", async () => {
  const sent = [];
  const deps = {
    config: () => ({ agent: "lola@mini.local", devices: { toy: { origin: "http://127.0.0.1", key: "key" } } }),
    self: () => ({}),
    call: async () => ({ assignedAgent: "lola@mini.local", capabilities: ["display.video"], capabilityDefinitions: { "display.video": builtinCapabilities["display.video"] }, streams: [] }),
    exchange: async (_o, _i, _k, body) => (sent.push(body), { ok: true, value: { shown: true } }),
    state: { guard: () => ({ signal: undefined, check() {}, close() {} }), clearIfActive() {}, active: () => ({}) },
  };
  await executeTool("device_play_video", { device: "toy", data: clip(picture(1), picture(2)), fps: 10, loop: true }, undefined, deps);
  assert.deepEqual(sent[0].args, { mime: "video/x-motion-jpeg", data: clip(picture(1), picture(2)), fps: 10, loop: true });
  await assert.rejects(executeTool("device_play_video", { device: "toy", data: Buffer.from("nope").toString("base64"), fps: 10 }, undefined, deps), /Invalid/);
  assert.equal(sent.length, 1);
});
