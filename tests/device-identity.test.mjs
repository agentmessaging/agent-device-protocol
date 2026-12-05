// S011: what a device is, proof that it is genuine, and the serial its owner shares
import test from "node:test";
import assert from "node:assert/strict";
import { identity, nonce, checkAbout, checkSerial, makerBatch, genuineProof, verifyGenuine } from "../packages/sdk/index.mjs";
import { Controller } from "../packages/sdk/controller.mjs";

const maker = identity(), batch = identity(), device = identity().key, controller = identity();
const about = { maker: "Acme", model: "Bear 1", hardware: "rev B", firmware: "1.2.0" };
const later = new Date(Date.now() + 365 * 86400000).toISOString();
const statement = makerBatch(maker.secret, { maker: "Acme", model: "Bear 1", batchKey: batch.key, notAfter: later });
const challenge = nonce();
const genuine = (over = {}) => ({ statement, proof: genuineProof(batch.secret, { deviceKey: device, controllerKey: controller.key, challenge, ...over }) });
const check = (g, over = {}) => verifyGenuine(g, { deviceKey: device, controllerKey: controller.key, challenge, about, makers: [{ name: "Acme", key: maker.key }], ...over });

test("about: bounded text, unknown or malformed fields drop the field, not the device", () => {
  assert.deepEqual(checkAbout(about), about);
  assert.deepEqual(checkAbout({ maker: "Acme", model: "Bear 1" }), { maker: "Acme", model: "Bear 1" });
  for (const bad of [null, [], { maker: "Acme" }, { ...about, owner: "x" }, { ...about, model: "x".repeat(65) }, { ...about, maker: "a\nb" }, { ...about, firmware: 3 }])
    assert.equal(checkAbout(bad), null, JSON.stringify(bad));
  assert.equal(checkSerial("SN-0001"), "SN-0001");
  assert.equal(checkSerial(""), null);
  assert.equal(checkSerial("x".repeat(65)), null);
});

test("a valid proof from a trusted maker is genuine", () => {
  assert.deepEqual(check(genuine()), { state: "genuine", maker: "Acme", model: "Bear 1" });
});

test("a proof is bound to this device, this controller and this request", () => {
  assert.equal(check(genuine({ deviceKey: identity().key })).state, "not-verified");
  assert.equal(check(genuine({ controllerKey: identity().key })).state, "not-verified");
  assert.equal(check(genuine({ challenge: nonce() })).state, "not-verified");
});

test("untrusted maker, expired or revoked batch, wrong model, bad signature, too large: not verified", () => {
  assert.match(check(genuine(), { makers: [{ name: "Other", key: identity().key }] }).reason, /trusted maker/);
  const old = makerBatch(maker.secret, { maker: "Acme", model: "Bear 1", batchKey: batch.key, notAfter: "2020-01-01" });
  assert.match(check({ ...genuine(), statement: old }).reason, /expired/);
  assert.match(check(genuine(), { revoked: [batch.key] }).reason, /revoked/);
  assert.match(check(genuine(), { about: { maker: "Acme", model: "Bear 2" } }).reason, /another maker or model/);
  const forged = { statement, proof: genuineProof(identity().secret, { deviceKey: device, controllerKey: controller.key, challenge }) };
  assert.match(check(forged).reason, /bad signature/);
  assert.match(check({ ...genuine(), extra: "x".repeat(3000) }).reason, /too large/);
  assert.deepEqual(check(undefined), { state: "says", reason: "no proof" });
});

test("the controller keeps what the device says, the check, and the shared serial", async () => {
  const agent = "bear@host.local";
  let reg = (challenge) => ({
    type: "register", to: controller.key, challenge, assignedAgent: agent, capabilities: ["device.health"], streams: [],
    about, serial: "SN-0001",
    genuine: { statement, proof: genuineProof(batch.secret, { deviceKey: device, controllerKey: controller.key, challenge }) },
  });
  const c = new Controller({ transport: { call: async () => reg(nonce()) }, makers: [{ name: "Acme", key: maker.key }] });
  c.addAgent({ address: agent, identity: controller });
  await c.registerDevice(agent, { key: device, endpoint: "http://127.0.0.1:23110" });
  let d = c.inventory(agent)[0];
  assert.deepEqual(d.about, about);
  assert.deepEqual(d.genuine, { state: "genuine", maker: "Acme", model: "Bear 1" });
  assert.equal(d.serial, "SN-0001");
  // A device without these fields works as before
  reg = (challenge) => ({ type: "register", to: controller.key, challenge, assignedAgent: agent, capabilities: ["device.health"], streams: [] });
  await c.refresh(agent, device);
  d = c.inventory(agent)[0];
  assert.equal(d.state, "online");
  assert.equal(d.about, null);
  assert.equal(d.serial, null);
  assert.equal(d.genuine.state, "says");
  await c.stop();
});

test("device_list shows what each device is and whether it is genuine", async () => {
  const { executeTool } = await import("../apps/controller/tools.mjs");
  const deps = {
    config: () => ({ agent: "bear@host.local", devices: { toy: { name: "toy", origin: "http://127.0.0.1:23110", key: device } }, makers: [{ name: "Acme", key: maker.key }] }),
    self: () => controller,
    call: async () => {
      const challenge = nonce();
      return { type: "register", to: controller.key, challenge, assignedAgent: "bear@host.local", capabilities: [], streams: [], about,
        genuine: { statement, proof: genuineProof(batch.secret, { deviceKey: device, controllerKey: controller.key, challenge }) } };
    },
    state: { active: () => ({}), clearIfActive() {} },
  };
  const [toy] = JSON.parse((await executeTool("device_list", {}, undefined, deps)).content[0].text);
  assert.deepEqual(toy.about, about);
  assert.deepEqual(toy.genuine, { state: "genuine", maker: "Acme", model: "Bear 1" });
  assert.equal(toy.serial, null);
});
