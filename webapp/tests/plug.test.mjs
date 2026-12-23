import test from 'node:test';
import assert from 'node:assert/strict';
import { offQuestions, plugActions } from '../src/lib/plug.js';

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
});

test('confirmation names what is uncertain', () => {
  assert.deepEqual(offQuestions({ link: 'online', job_state: 'FINISH' }), ['plug_ask']);
  assert.deepEqual(offQuestions({ link: 'offline', job_state: 'FINISH' }), ['plug_ask', 'plug_ask_gone']);
  assert.deepEqual(offQuestions({ link: 'offline', job_state: 'RUNNING' }), ['plug_ask', 'plug_ask_gone', 'plug_ask_last']);
});
