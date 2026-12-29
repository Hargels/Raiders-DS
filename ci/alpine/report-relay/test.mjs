// node ci/alpine/report-relay/test.mjs [report.json]: the relay against a stand-in for GitHub; with a file, a report the app's own code packed (dm/tools/tests/test_android_report.py)
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import worker, { LIMITS, allowed, check, plain } from "./worker.js";

const calls = [];
let next = [];
globalThis.fetch = async (url, o) => { const b = JSON.parse(o.body); calls.push({ url, method: o.method, body: b, auth: o.headers.authorization }); return new Response("{}", { status: next.shift() ?? 201 }); };
const env = { GITHUB_TOKEN: "t", REPO: "o/logs" };
const good = { v: 1, id: "K7Q2-M4XD", app: "2.0.774", build: "Alpine test", title: "0400486024DEC000", game: "A game", what: "picture", note: "Mist at the gate @someone\nsecond line", from: "x", model: "AYN Thor",
  chip: "SM8550", driver: "Turnip", end: "", android: 33, ram: 16, played: 1050, auto: false, digest: "== log digest\n```x```", log: "0400486024DEC000-20261224-171054.log", bytes: 10, gz: "H4sIAAAAAAAA/wMAAAAAAAAAAAA=", pictures: ["/9j/AAAA", "nope"] };
let ip = 0;
const send = (r, e = env, h = {}) => { const b = JSON.stringify(r); return worker.fetch(new Request("https://r.example/", { method: "POST", body: b, headers: { "content-length": String(b.length), "cf-connecting-ip": `ip${ip++}`, ...h } }), e); };

let a = await send(good);
assert.deepEqual([a.status, await a.json()], [200, { ok: true, id: "K7Q2-M4XD" }]);
assert.equal(calls.length, 3);   // the log, one real picture, the issue
assert.match(calls[0].url, /^https:\/\/api\.github\.com\/repos\/o\/logs\/contents\/reports\/\d{4}\/\d\d\/\d\d\/K7Q2-M4XD\.log\.gz$/);
assert.equal(calls[0].body.content, good.gz);
assert.match(calls[1].url, /K7Q2-M4XD-1\.jpg$/);
assert.equal(calls[2].body.title, "A game: picture looks wrong (K7Q2-M4XD)");
assert.ok(!/@someone/.test(calls[2].body.body) && calls[2].body.body.includes("> second line") && calls[2].body.body.includes("18 min") && !calls[2].body.body.includes("```x```"));
assert.ok(calls.every((c) => c.auth === "Bearer t"));
calls.length = 0; next = [409, 201];                       // two at once: tried again
assert.equal((await send({ ...good, pictures: [] })).status, 200); assert.equal(calls.length, 3);
calls.length = 0; next = [422];                            // the same report again: no second issue
assert.equal((await send(good)).status, 200); assert.equal(calls.length, 1);
calls.length = 0; next = [500];
assert.equal((await send(good)).status, 502);
calls.length = 0;
for (const bad of [null, {}, { ...good, id: "../../x" }, { ...good, log: "../a.log" }, { ...good, gz: "PK" }, { ...good, what: "constructor" }, { ...good, app: "9.9" }, { ...good, title: "x" }, { ...good, v: 2 }]) assert.equal((await send(bad)).status, 400);
assert.equal((await send(good, env, { "content-length": String(LIMITS.body + 1) })).status, 413);
assert.equal((await send(good, { ...env, PAUSED: "1" })).status, 503);
assert.equal((await send(good, { REPO: "o/logs" })).status, 503);
assert.equal((await worker.fetch(new Request("https://r.example/"), env)).status, 200);
assert.equal(calls.length, 0);
for (let i = 0; i < LIMITS.perHour; i++) assert.ok(allowed("one", 9e12));
assert.ok(!allowed("one", 9e12)); assert.ok(allowed("two", 9e12)); assert.ok(allowed("one", 9e12 + 3.7e6));
assert.equal(plain("a\n[x](y) <b>", 99), "a \\[x\\]\\(y\\) \\<b\\>");
if (process.argv[2]) { const r = check(JSON.parse(readFileSync(process.argv[2], "utf8"))); assert.ok(r, "the app's own report is refused"); console.log(JSON.stringify({ ...r, gz: r.gz.length, digest: r.digest.length })); }
console.log("ok relay");
