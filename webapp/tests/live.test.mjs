// Header: status dot and the course of an update as seen by any browser.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { dot, next, outdated, running, start } from '../src/lib/live.js';

const online = [{ id: 0, name: 'Drucker', link: 'online' }];
const ok = (data) => ({ ok: true, status: 200, data: { version: '1.0.0', uptime_s: 500, printers: online, ...data } });
const gone = { ok: false, status: 0, data: { error: 'network' } };
// Plays replies one second apart.
const play = (list, st = start(), t0 = 0) => list.reduce((s, r, i) => next(s, r, t0 + i * 1000), st);

test('dot: printer connected, off, device gone', () => {
  assert.equal(dot(start()), 'unknown');
  assert.equal(dot(play([ok()])), 'ok');
  assert.equal(dot(play([ok({ printers: [{ ...online[0], link: 'offline' }] })])), 'off');
  assert.equal(dot(play([ok({ printers: [] })])), 'off');
  assert.equal(dot(play([ok({ printers: [{ ...online[0], link: 'offline' }, { ...online[0], id: 1 }] })])), 'ok');
  assert.equal(dot(play([ok(), gone])), 'ok', 'one lost answer does not count');
  assert.equal(dot(play([ok(), gone, gone])), 'lost');
  assert.equal(dot(play([ok(), gone, gone, ok()])), 'ok');
  assert.equal(dot(play([ok(), gone, { ok: false, status: 503, data: {} }, gone])), 'ok', 'eine Fehlerantwort ist auch eine Antwort');
});

const step = (phase, percent = 0) => ok({ update: { phase, percent, version: '1.1.0' } });

test('update: progress, restart, new version', () => {
  let st = play([ok(), step('preparing'), step('writing', 40)]);
  assert.equal(dot(st), 'update');
  assert.equal(st.update.percent, 40);
  assert.equal(outdated(st), false);
  st = play([step('writing', 97), step('verifying', 100), step('restarting', 100), gone, gone, gone], st, 3000);
  assert.equal(st.update.phase, 'restarting');
  assert.equal(dot(st), 'update', 'Stille gehört zum Neustart');
  st = next(st, ok({ version: '1.1.0', uptime_s: 6 }), 20000);
  assert.equal(st.update.phase, 'done');
  assert.ok(outdated(st) && !running(st));
});

test('restart without a message seen before', () => {
  const st = play([ok(), step('writing', 96), gone, gone]);
  assert.equal(st.update.phase, 'restarting');
  assert.equal(st.update.version, '1.1.0');
});

test('device returns to the old version', () => {
  const st = play([ok(), step('restarting', 100), gone, gone, ok({ uptime_s: 5 })]);
  assert.equal(st.update.phase, 'unchanged');
  assert.equal(st.update.version, '1.0.0');
  assert.equal(outdated(st), false);
});

test('connection drops while writing', () => {
  const st = play([ok(), step('writing', 40), gone, gone]);
  assert.equal(dot(st), 'lost');
  assert.equal(dot(next(st, step('writing', 60), 9000)), 'update');
});

test('device does not come back after the update', () => {
  let st = play([ok(), step('restarting', 100), gone, gone]);
  assert.equal(dot(st), 'update');
  st = next(st, gone, 130000);
  assert.equal(dot(st), 'lost');
});

test('error: the device reports it for a while', () => {
  let st = play([ok(), step('writing', 10), ok({ update: { phase: 'failed', percent: 10, version: '1.1.0', error: 'verify' } })]);
  assert.equal(st.update.error, 'verify');
  assert.equal(running(st), false);
  st = next(st, ok(), 70000);
  assert.equal(st.update, null);
});

test('page was asleep during the update', () => {
  const st = play([ok(), ok({ version: '1.1.0', uptime_s: 90 })]);
  assert.ok(outdated(st));
  assert.equal(outdated(play([ok({ version: '1.1.0' })])), false);
});

test('safe mode: shown while the device reports it', () => {
  assert.equal(start().safe, false);
  const st = play([ok({ safe: true })]);
  assert.equal(st.safe, true);
  assert.equal(play([gone, gone], st).safe, true, 'still known while it restarts');
  assert.equal(play([ok()], st).safe, false);
});
