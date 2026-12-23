// QR codes: compared with a known good encoder (qrcodegen, as shipped with LVGL): size and the first digits of the
// SHA-256 over the modules of all eight masks, 0 and 1 row by row.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { qr, qrPath, remainder } from '../src/lib/qr.js';

const KNOWN = [
  ['A', 21, '5fe7cb22b81dfac0'],
  ['http://spulwart.local/#spool=1', 29, 'a0cf3a97b8ede31f'],
  ['http://spulwart.local/#spool=1234567890', 29, 'e7de87fa4b70ec8f'],
  ['x'.repeat(60), 33, 'f49f35b7110da01c'],
  ['y'.repeat(84), 37, '64dabd96cd8c5571'],
  ['z'.repeat(106), 41, '30701b77f9b0e5af'],
];

test('same modules as the reference', () => {
  for (const [text, size, hash] of KNOWN) {
    const all = [0, 1, 2, 3, 4, 5, 6, 7].map((mask) => qr(text, mask));
    assert.ok(all.every((m) => m.length === size && m.every((r) => r.length === size)), text);
    const bits = all.map((m) => m.flat().map((x) => (x ? '1' : '0')).join('')).join('');
    assert.equal(createHash('sha256').update(bits).digest('hex').slice(0, 16), hash, text);
    const auto = JSON.stringify(qr(text));   // without a mask: one of the eight
    assert.ok(all.some((m) => JSON.stringify(m) === auto), text);
  }
});

test('limits', () => {
  assert.throws(() => qr('x'.repeat(107)), RangeError);
  assert.throws(() => qr('ä'.repeat(54)), RangeError);   // counted in bytes
  assert.equal(remainder([0, 0, 0], 10).length, 10);
});

test('path covers exactly the dark modules', () => {
  const m = qr('http://spulwart.local/#spool=17'), seen = m.map((r) => r.map(() => false));
  for (const [, x, y, len] of qrPath(m).matchAll(/M(\d+) (\d+)h(\d+)v1H\d+z/g)) for (let i = 0; i < Number(len); i++) seen[y][Number(x) + i] = true;
  assert.deepEqual(seen, m);
});
