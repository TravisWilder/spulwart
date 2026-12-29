// Tests for automatic drying: notice in the printer tile and humidity chart. Made-up data only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { autoState, dampness, fromClock, GOALS, humidityChart, nearest, planProblem, planWindow, toClock } from '../src/lib/autodry.js';

const unit = (id, phase, more = {}) => ({ id, humidity_pct: 43, auto: { phase, goal: 30, ...more }, dry: {} });
const printer = (units, auto = {}) => ({ link: 'online', units, dry_auto: { on: true, ready: true, ...auto } });

test('nothing to say: switched off, offline or all dry', () => {
  assert.equal(autoState({ link: 'online', units: [] }), null);
  assert.equal(autoState(printer([unit(0, 'due')], { on: false })), null);
  assert.equal(autoState({ ...printer([unit(0, 'due')]), link: 'offline' }), null);
  assert.equal(autoState(printer([unit(0, 'idle', { goal: 0 }), { id: 1 }])), null);
});

test('watching: says so, and names what is too damp but not for long enough', () => {
  let s = autoState(printer([unit(0, 'idle'), { id: 1 }]));
  assert.deepEqual([s.quiet, s.pending.length], [true, 0]);
  s = autoState(printer([unit(0, 'idle', { due_at: 1800000000 }), unit(1, 'idle')]));
  assert.deepEqual([s.quiet, s.pending.map((u) => u.id)], [true, [0]]);
  s = autoState(printer([unit(0, 'idle', { due_at: 1800000000 }), unit(1, 'due')]));
  assert.deepEqual([s.quiet, s.pending.length, s.due.length], [false, 1, 1]);
});

test('watching: names what is red without a suggestion, each AMS once', () => {
  const plan = { plan: 'auto', margin: 5 };
  const at = (id, rh, more) => ({ ...unit(id, 'idle', more), humidity_pct: rh });
  const ids = (s) => [s.quiet, s.damp.map((u) => u.id), s.pending.map((u) => u.id)];
  assert.deepEqual(ids(autoState(printer([at(0, 31), at(1, 36), at(128, 25)], plan))), [true, [1], []]);
  assert.deepEqual(ids(autoState(printer([at(0, 34), at(1, 30)], plan))), [true, [], []]);
  assert.deepEqual(ids(autoState(printer([at(0, 42, { due_at: 1800000000 }), at(1, 36)], plan))), [true, [1], [0]]);
  assert.deepEqual(ids(autoState(printer([at(1, 36)]))), [true, [], []]);   // no schedule: the limit is 40
  assert.deepEqual(ids(autoState({ ...printer([at(1, 36)], plan), link: 'offline' })), [true, [], []]);
});

test('what is due, running and waiting', () => {
  let s = autoState(printer([unit(0, 'due'), unit(1, 'idle'), unit(128, 'due')]));
  assert.deepEqual([s.due.map((u) => u.id), s.active, s.wait], [[0, 128], false, '']);
  s = autoState(printer([unit(0, 'drying', { heating: true }), unit(1, 'queued'), unit(128, 'starting', { heating: true })]));
  assert.deepEqual([s.heating.map((u) => u.id), s.active, s.wait], [[0, 128], true, '']);
  assert.equal(autoState(printer([unit(0, 'drying')])).quiet, true);   // started by hand
  s = autoState(printer([unit(0, 'queued')], { ready: false }));
  assert.equal(s.wait, 'busy');
  const blocked = { ...unit(0, 'queued'), dry: { why: 'outlet' } };
  assert.equal(autoState(printer([blocked])).wait, 'blocked');
  assert.equal(autoState(printer([blocked, unit(1, 'queued')])).wait, 'soon');
  // Cooling down only counts if it was dried here.
  assert.equal(autoState(printer([unit(0, 'cooling')])).quiet, true);
  assert.equal(autoState(printer([unit(0, 'cooling', { pass: 1 })])).cooling.length, 1);
  assert.equal(autoState(printer([unit(0, 'stuck')])).stuck.length, 1);
});

test('schedule: also shown while the printer is off, waits for the window', () => {
  const off = (units, auto) => ({ ...printer(units, { plan: 'ask', ...auto }), link: 'offline' });
  let s = autoState(off([unit(0, 'due'), unit(1, 'drying', { heating: true })]));
  assert.deepEqual([s.due.length, s.heating.length, s.active], [1, 0, false]);   // "drying" is outdated
  assert.equal(autoState(off([])).quiet, true);
  s = autoState(off([unit(0, 'queued')], { wait_window: true, ready: false }));
  assert.equal(s.wait, 'window');
  assert.equal(autoState(off([unit(0, 'queued')])).wait, 'offline');
  assert.equal(autoState(printer([unit(0, 'queued')], { plan: 'auto', wait_window: true })).wait, 'window');
});

test('time window: open, today, tomorrow or later', () => {
  const at = (d, h) => new Date(2026, 0, d, h).getTime();
  const w = (d, h) => planWindow({ plan: 'auto', from: at(d, 23) / 1000, to: at(d + 1, 6) / 1000 }, at(5, h));
  assert.deepEqual([w(4, 3).open, w(4, 3).to], [true, at(5, 6)]);
  assert.deepEqual([w(5, 12).open, w(5, 12).day, w(6, 12).day, w(7, 12).day], [false, 'today', 'tomorrow', 'later']);
  assert.equal(planWindow({ plan: 'auto' }, 0), null);
  assert.equal(planWindow({ from: 1, to: 2 }, 0), null);
});

test('schedule form: what the device would reject', () => {
  assert.deepEqual([toClock(1380), toClock(5), fromClock('23:00'), fromClock('06:30:00')], ['23:00', '00:05', 1380, 390]);
  const p = { on: true, ask: false, days: 127, from: 1380, to: 360 };
  assert.equal(planProblem(p), '');
  assert.equal(planProblem({ ...p, to: 1500 % 1440 }), 'plan_short');
  assert.equal(planProblem({ ...p, to: 1380 }), 'plan_short');
  assert.equal(planProblem({ ...p, from: fromClock('') }), 'plan_short');
  assert.equal(planProblem({ ...p, days: 0 }), 'plan_no_day');
  assert.equal(planProblem({ ...p, days: 0, ask: true }), '');
  assert.equal(planProblem({ ...p, days: 0, on: false }), '');
});

test('targets as the device accepts them', () => {
  assert.deepEqual(GOALS.slice(0, 4), [0, -1, 10, 15]);
  assert.equal(GOALS.at(-1), 60);
});

test('color of the humidity: target, limit of the schedule, otherwise the one of the suggestion', () => {
  const at = (rh, auto = {}, more = {}) => dampness(printer([], auto), { ...unit(0, 'idle', more), humidity_pct: rh });
  const plan = { plan: 'auto', margin: 5 };
  assert.deepEqual([25, 30, 31, 34, 35, 60].map((rh) => at(rh, plan).level), ['', '', 'warn', 'warn', 'bad', 'bad']);
  assert.deepEqual(at(32, plan), { level: 'warn', goal: 30, limit: 35 });
  // Without a schedule, or with one that only dries what was approved: from where it is suggested.
  assert.deepEqual([at(39).level, at(40).level, at(39, { plan: 'ask', margin: 5 }).level], ['warn', 'bad', 'warn']);
  // Nothing to compare with: stays as it is.
  assert.equal(at(80, { on: false }), null);
  assert.equal(at(80, {}, { goal: 0 }), null);
  assert.equal(at(undefined), null);
  assert.equal(dampness(printer([]), { id: 0, humidity_pct: 80 }), null);
  assert.equal(dampness({}, unit(0, 'idle')), null);
});

test('chart: gaps interrupt the line, heating becomes a band', () => {
  const box = { w: 230, h: 120, left: 30, top: 10, bottom: 10 };
  assert.equal(humidityChart({ rh: [] }, box), null);
  assert.equal(humidityChart({ rh: [null, 40], heating: [0, 0] }, box), null);
  const c = humidityChart({ rh: [40, 42, null, 20, 10], heating: [0, 0, 0, 1, 1], end: 1800000000, step_s: 1800 }, box, 30);
  assert.equal(c.top, 50);
  assert.equal(c.line.match(/M/g).length, 2);
  assert.deepEqual(c.heat, [[180, 230]]);
  assert.equal(c.time(4) - c.time(0), 4 * 1800 * 1000);
  assert.deepEqual([nearest(c, box, 0), nearest(c, box, 130), nearest(c, box, 999)], [0, 2, 4]);
  assert.equal(humidityChart({ rh: [71, 70], heating: [0, 0], end: 1, step_s: 1 }, box).top, 80);
});
