import test from 'node:test';
import assert from 'node:assert/strict';
import { amountOf, dryDone, isLow, levelOf, shows, tempsOf, unitName } from '../src/lib/tile.js';

test('how full a spool is', () => {
  assert.equal(levelOf({ spool_g: 612, spool_full: 1000, remain_pct: 5 }), 61);   // the scale knows better than the printer
  assert.equal(levelOf({ spool_g: 1020, spool_full: 1000 }), 100);
  assert.equal(levelOf({ spool_g: 0, spool_full: 1000 }), 0);
  assert.equal(levelOf({ spool_g: 300 }), null);   // nominal weight unknown
  assert.equal(levelOf({ remain_pct: 40 }), 40);
  assert.equal(levelOf({}), null);
});

test('amount and warning', () => {
  assert.equal(amountOf({ spool_g: 612, remain_pct: 5 }), '612 g');
  assert.equal(amountOf({ spool_g: 190, spool_est: true }), '≈ 190 g');
  assert.equal(amountOf({ remain_pct: 0 }), '0 %');
  assert.equal(amountOf({}), '');
  assert.equal(isLow({ spool_g: 99 }, 100), true);
  assert.equal(isLow({ spool_g: 100, remain_pct: 3 }, 100), false);
  assert.equal(isLow({ remain_pct: 9 }, 100), true);
  assert.equal(isLow({}, 100), false);
});

test('is there a spool to show', () => {
  assert.equal(shows({ loaded: true }), true);
  assert.equal(shows({ loaded: false, present: false, unfed: true, spool_id: 2 }), true);   // lies in an AMS HT, not fed in
  assert.equal(shows({ loaded: false, present: false, spool_id: 2 }), false);               // assigned, not inserted yet
  assert.equal(shows({ loaded: false, present: true }), false);
});

test('progress of the drying', () => {
  assert.equal(dryDone({ left_min: 360, set_hours: 12 }), 50);
  assert.equal(dryDone({ left_min: 900, set_hours: 12 }), 0);   // extended at the printer
  assert.equal(dryDone({ left_min: 360 }), null);
  assert.equal(dryDone({ left_min: 0, set_hours: 12 }), null);
  assert.equal(dryDone(undefined), null);
});

test('temperatures and names', () => {
  assert.deepEqual(tempsOf({ chamber: 27, bed: 0, nozzle_right: 30, nozzle_left: 31 }), [['nozzle_left', 31, undefined], ['nozzle_right', 30, undefined], ['bed', 0, undefined], ['chamber', 27, undefined]]);
  assert.deepEqual(tempsOf({ nozzle: 187, bed: 55 }, { nozzle: 220 }), [['nozzle', 187, 220], ['bed', 55, undefined]]);
  assert.deepEqual(tempsOf(undefined), []);
  assert.equal(unitName(0), 'AMS-A');
  assert.equal(unitName(128), 'AMS HT-A');
});
