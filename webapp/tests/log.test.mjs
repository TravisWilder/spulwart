import { test } from 'node:test';
import assert from 'node:assert/strict';
import { levelOf, keep, append } from '../src/lib/log.js';

test('level of a line', () => {
  assert.equal(levelOf('I (1234) net: up'), 'I');
  assert.equal(levelOf('E (5) x: bad'), 'E');
  assert.equal(levelOf('ESP-ROM:esp32s3'), '');
  assert.equal(levelOf('I am text'), '');
});

test('filter keeps continuation lines with their message', () => {
  const lines = ['boot', 'I (1) a: x', 'W (2) b: y', '  more', 'I (3) c: z', 'E (4) d: bad'];
  assert.deepEqual(keep(lines, ''), lines);
  assert.deepEqual(keep(lines, 'W'), ['W (2) b: y', '  more', 'E (4) d: bad']);
  assert.deepEqual(keep(lines, 'E'), ['E (4) d: bad']);
  assert.equal(keep(lines, 'I').length, 5);
});

test('append parts, mark a gap, limit the length', () => {
  let r = append([], 0, { first: 7, text: 'a\nb\n' });
  assert.deepEqual(r, { lines: ['a', 'b'], lost: false });   // the first read starts wherever the device does
  r = append(r.lines, 9, { first: 7, text: 'c\n' });
  assert.deepEqual(r.lines, ['a', 'b', 'c']);
  r = append(r.lines, 10, { first: 20, text: 'x\n' });
  assert.deepEqual(r, { lines: ['a', 'b', 'c', '…', 'x'], lost: true });
  assert.deepEqual(append(r.lines, 21, { first: 20, text: '' }).lines, r.lines);
  assert.deepEqual(append(['a', 'b'], 2, { first: 0, text: 'c\nd\n' }, 3).lines, ['b', 'c', 'd']);
});
