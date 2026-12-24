// Tests for several printers. Made-up data only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { choose, lamp, withPrinter } from '../src/lib/printers.js';

test('address and choice', () => {
  assert.equal(withPrinter('/api/status', 0), '/api/status');
  assert.equal(withPrinter('/api/status', 2), '/api/status?printer=2');
  assert.equal(withPrinter('/api/x?a=1', 1), '/api/x?a=1&printer=1');
  assert.equal(choose([{ id: 0 }, { id: 2 }], 2), 2);
  assert.equal(choose([{ id: 1 }], 0), 1);   // only the second one is configured
  assert.equal(choose([], 2), 0);
});

test('status dot', () => {
  assert.equal(lamp({ link: 'offline', job_state: '' }), 'bad');
  assert.equal(lamp({ link: 'online', job_state: 'FAILED' }), 'ok');   // cancelled: the printer is ready
  assert.equal(lamp({ link: 'online', job_state: 'PAUSE' }), 'warn');
  assert.equal(lamp({ link: 'online', job_state: 'RUNNING', problem: true }), 'warn');
  assert.equal(lamp({ link: 'online', job_state: 'IDLE', problem: false }), 'ok');
});
