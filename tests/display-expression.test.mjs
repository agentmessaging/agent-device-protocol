// S007: display.expression, its arguments, the device's own list of names, and the controller tool
import test from "node:test";
import assert from "node:assert/strict";
import {
  builtinCapabilities,
  validateSchema,
  validateArguments,
  checkExpression,
  EXPRESSIONS,
} from "../packages/sdk/capabilities.mjs";
import { executeTool } from "../apps/controller/tools.mjs";

const args = builtinCapabilities["display.expression"].args;

test("the definition stays inside the bounded schema subset", () => {
  assert.doesNotThrow(() => validateSchema(args));
  assert.equal(EXPRESSIONS.length, 16);
  assert.deepEqual(args.required, ["expression"]);
});

test("arguments: a known name, optional bounded fields, nothing else", () => {
  for (const ok of [
    { expression: "love" },
    { expression: "neutral", intensity: 0, durationMs: 0, look: "left" },
    { expression: "wink", intensity: 1, durationMs: 600000 },
  ])
    assert.doesNotThrow(() => validateArguments(args, ok));
  for (const bad of [
    {},
    { expression: "furious" },
    { expression: "happy", intensity: 1.5 },
    { expression: "happy", durationMs: 1.5 },
    { expression: "happy", durationMs: -1 },
    { expression: "happy", look: "behind" },
    { expression: "happy", picture: "data" },
  ])
    assert.throws(() => validateArguments(args, bad), undefined, JSON.stringify(bad));
});

test("a name the device did not advertise is refused; no valid list leaves it to the device", () => {
  const offered = {
    args: { ...args, properties: { ...args.properties, expression: { ...args.properties.expression, enum: ["neutral", "happy"] } } },
  };
  assert.doesNotThrow(() => checkExpression(offered, { expression: "happy" }));
  assert.throws(() => checkExpression(offered, { expression: "love" }), /not offered/);
  assert.doesNotThrow(() => checkExpression(undefined, { expression: "love" }));
  const odd = { args: { properties: { expression: { enum: ["neutral", "<script>"] } } } };
  assert.doesNotThrow(() => checkExpression(odd, { expression: "love" }));
});

test("an icon is one emoji the device lists; a device that lists none shows none", () => {
  const offered = {
    args: { ...args, properties: { ...args.properties, icon: { type: "string", maxLength: 32, enum: ["🍕", "❤️", "✈️"] } } },
  };
  assert.doesNotThrow(() => validateArguments(args, { expression: "excited", icon: "🍕" }));
  assert.doesNotThrow(() => checkExpression(offered, { expression: "excited", icon: "🍕" }));
  assert.doesNotThrow(() => checkExpression(offered, { expression: "love", icon: "❤️" }));
  assert.throws(() => checkExpression(offered, { expression: "happy", icon: "🍔" }), /not offered/);
  for (const bad of ["pizza", "🍕🍕", "", "<b>"])
    assert.throws(() => checkExpression(offered, { expression: "happy", icon: bad }), /not an emoji/, bad);
  assert.throws(() => checkExpression({ args }, { expression: "happy", icon: "🍕" }), /not offered/);
  assert.doesNotThrow(() => checkExpression(undefined, { expression: "happy", icon: "🍕" }));
});

test("device_express sends only the given fields, and refuses names the device does not show", async () => {
  const sent = [];
  const definition = {
    ...builtinCapabilities["display.expression"],
    args: { ...args, properties: { ...args.properties, expression: { ...args.properties.expression, enum: ["neutral", "love"] } } },
  };
  const deps = {
    config: () => ({ agent: "lola@mini.local", devices: { toy: { origin: "http://127.0.0.1", key: "key" } } }),
    self: () => ({}),
    call: async () => ({
      assignedAgent: "lola@mini.local",
      capabilities: ["display.expression"],
      capabilityDefinitions: { "display.expression": definition },
      streams: [],
    }),
    exchange: async (_origin, _id, _key, body) => {
      sent.push(body);
      return { ok: true, value: { shown: true } };
    },
    state: {
      guard: () => ({ signal: undefined, check() {}, close() {} }),
      clearIfActive() {},
      active: () => ({}),
    },
  };
  await executeTool("device_express", { device: "toy", expression: "love", durationMs: 3000 }, undefined, deps);
  assert.deepEqual(sent, [
    { type: "invoke", capability: "display.expression", args: { expression: "love", durationMs: 3000 } },
  ]);
  definition.args.properties.icon = { type: "string", maxLength: 32, enum: ["❤️"] };
  await executeTool("device_express", { device: "toy", expression: "love", icon: "❤️" }, undefined, deps);
  assert.deepEqual(sent[1].args, { expression: "love", icon: "❤️" });
  await assert.rejects(executeTool("device_express", { device: "toy", expression: "love", icon: "🍕" }, undefined, deps), /not offered/);
  sent.length = 1;
  await assert.rejects(
    executeTool("device_express", { device: "toy", expression: "angry" }, undefined, deps),
    /not offered/,
  );
  assert.equal(sent.length, 1);
});
