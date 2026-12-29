// The API description, the permissions of the access keys and the registered addresses
// must match.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';

const root = new URL('../../firmware/', import.meta.url);
const text = (p) => readFileSync(new URL(p, root), 'utf8');
const doc = JSON.parse(text('main/web/openapi.json'));
const allowed = [...text('components/core/src/access.cpp').matchAll(/\{"(\/api\/[^"]+)", (true|false), Need::(Read|Write)\}/g)]
  .map((m) => `${m[2] === 'true' ? 'post' : 'get'} ${m[1]}`).sort();

test('exactly the addresses a key may use', () => {
  const described = Object.entries(doc.paths).flatMap(([p, ops]) => Object.keys(ops).map((m) => `${m} ${p}`)).sort();
  assert.ok(allowed.length > 10);
  assert.deepEqual(described, allowed);
});

test('every address exists in the firmware', () => {
  const src = readdirSync(new URL('main/', root)).filter((f) => /^web.*\.cpp$/.test(f)).map((f) => text(`main/${f}`)).join('\n');
  for (const p of Object.keys(doc.paths)) assert.ok(src.includes(`"${p}"`), p);
});

// A handler too many is only reported in the log of the device, its address answers 404.
test('the web server has room for all addresses', () => {
  const src = readdirSync(new URL('main/', root)).filter((f) => /^web.*\.cpp$/.test(f)).map((f) => text(`main/${f}`)).join('\n');
  const count = src.match(/\{"\/[^"]*", (HTTP_\w+, )?\w+\}|add_route\(server, "\/[^"]*"/g).length;
  const room = Number(src.match(/max_uri_handlers = (\d+)/)[1]);
  assert.ok(count > 90, String(count));
  assert.ok(count <= room, `${count} of ${room}`);
});

test('references point to existing parts', () => {
  const refs = [...JSON.stringify(doc).matchAll(/"#\/components\/schemas\/(\w+)"/g)].map((m) => m[1]);
  assert.ok(refs.length > 10);
  for (const r of refs) assert.ok(doc.components.schemas[r], r);
});
