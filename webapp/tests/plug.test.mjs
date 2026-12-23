import test from 'node:test';
import assert from 'node:assert/strict';
import { afterNote, offQuestions, plugActions } from '../src/lib/plug.js';

const on = { known: true, on: true, after: 'off', block: '' };

test('smart plug buttons per state', () => {
  assert.deepEqual(plugActions(undefined), []);
  assert.deepEqual(plugActions({ known: false, after: 'off', block: '' }), []);
  assert.deepEqual(plugActions({ ...on, busy: true }), []);
  assert.deepEqual(plugActions({ ...on, on: false }), ['on']);
  assert.deepEqual(plugActions(on), ['off']);
  assert.deepEqual(plugActions({ ...on, block: 'printing' }), ['after']);
  assert.deepEqual(plugActions({ ...on, block: 'hot' }), ['cool']);
  assert.deepEqual(plugActions({ ...on, block: 'drying' }), ['cool']);
  assert.deepEqual(plugActions({ ...on, block: 'updating' }), []);
  assert.deepEqual(plugActions({ ...on, block: 'printing', after: 'wait_end' }), ['keep']);
  assert.deepEqual(plugActions({ ...on, after: 'wait_cool' }), ['off', 'keep']);
  // The plug of an AMS HT: only on and off, and not off while it is drying.
  const ht = { ...on, unit: 128 };
  assert.deepEqual([plugActions(ht), plugActions({ ...ht, block: 'drying' }), plugActions({ ...ht, on: false })], [['off'], [], ['on']]);
});

test('what switching off is waiting for', () => {
  assert.equal(afterNote(on), '');
  assert.equal(afterNote({ ...on, after: 'wait_end', block: 'printing' }), 'plug_after_set');
  assert.equal(afterNote({ ...on, after: 'wait_end', block: 'printing', after_dry: true }), 'plug_after_dry_set');
  assert.equal(afterNote({ ...on, after: 'wait_cool', block: 'hot' }), 'plug_cool_set');
  assert.equal(afterNote({ ...on, after: 'wait_cool', block: 'drying', after_dry: true }), 'plug_dry_set');
  assert.equal(afterNote({ ...on, after: 'wait_cool', after_dry: true }), 'plug_dry_set');   // between two stages nothing heats
});

test('confirmation names what is uncertain', () => {
  assert.deepEqual(offQuestions({ link: 'online', job_state: 'FINISH' }), ['plug_ask']);
  assert.deepEqual(offQuestions({ link: 'offline', job_state: 'FINISH' }), ['plug_ask', 'plug_ask_gone']);
  assert.deepEqual(offQuestions({ link: 'offline', job_state: 'RUNNING' }), ['plug_ask', 'plug_ask_gone', 'plug_ask_last']);
});
