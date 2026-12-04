// S009: an optional animation on display.expression and display.text, only from the device's own list
import test from "node:test";
import assert from "node:assert/strict";
import { builtinCapabilities, validateSchema, validateArguments, checkAnimation, ANIMATIONS, PLAIN_TEXT } from "../packages/sdk/capabilities.mjs";
import { executeTool } from "../apps/controller/tools.mjs";

const withList = (capability, list) => {
  const a = builtinCapabilities[capability].args;
  return { args: { ...a, properties: { ...a.properties, animation: { ...a.properties.animation, enum: list } } } };
};

test("both definitions stay inside the bounded schema subset and take the same names", () => {
  for (const c of ["display.expression", "display.text"]) {
    assert.doesNotThrow(() => validateSchema(builtinCapabilities[c].args));
    assert.deepEqual(builtinCapabilities[c].args.properties.animation.enum, ANIMATIONS);
  }
  assert.deepEqual(ANIMATIONS, ["none", "pulse", "bounce", "fade", "shake", "float", "rise"]);
  assert.throws(() => validateArguments(builtinCapabilities["display.text"].args, { text: "hi", animation: "spin" }));
});

test("an animation goes only to a device that lists it", () => {
  const toy = withList("display.expression", ["none", "bounce"]);
  assert.doesNotThrow(() => checkAnimation(toy, { expression: "happy", icon: "🎁", animation: "bounce" }));
  assert.doesNotThrow(() => checkAnimation(toy, { expression: "happy", animation: "none" }));
  assert.throws(() => checkAnimation(toy, { expression: "happy", animation: "shake" }), /not offered/);
  assert.throws(() => checkAnimation(PLAIN_TEXT, { text: "OMG", animation: "pulse" }), /not offered/);
  assert.doesNotThrow(() => checkAnimation(PLAIN_TEXT, { text: "OMG" }));
  assert.doesNotThrow(() => checkAnimation(undefined, { text: "OMG", animation: "pulse" }));
});

test("the tools pass the animation on only when given", async () => {
  const sent = [];
  const defs = { "display.text": withList("display.text", ANIMATIONS), "display.expression": withList("display.expression", ["none"]) };
  const deps = {
    config: () => ({ agent: "lola@mini.local", devices: { toy: { origin: "http://127.0.0.1", key: "key" } } }),
    self: () => ({}),
    call: async () => ({ assignedAgent: "lola@mini.local", capabilities: Object.keys(defs), capabilityDefinitions: defs, streams: [] }),
    exchange: async (_o, _i, _k, body) => (sent.push(body), { ok: true, value: { shown: true } }),
    state: { guard: () => ({ signal: undefined, check() {}, close() {} }), clearIfActive() {}, active: () => ({}) },
  };
  await executeTool("device_show_text", { device: "toy", text: "OMG", animation: "shake" }, undefined, deps);
  await executeTool("device_express", { device: "toy", expression: "happy" }, undefined, deps);
  assert.deepEqual(sent.map((b) => b.args), [{ text: "OMG", animation: "shake" }, { expression: "happy" }]);
  await assert.rejects(executeTool("device_express", { device: "toy", expression: "happy", animation: "bounce" }, undefined, deps), /not offered/);
  assert.equal(sent.length, 2);
});
