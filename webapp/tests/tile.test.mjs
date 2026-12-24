import test from 'node:test';
import assert from 'node:assert/strict';
import { amountOf, dryDone, isLow, levelOf, tempsOf, unitName } from '../src/lib/tile.js';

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

test('progress of the drying', () => {
  assert.equal(dryDone({ left_min: 360, set_hours: 12 }), 50);
  assert.equal(dryDone({ left_min: 900, set_hours: 12 }), 0);   // extended at the printer
  assert.equal(dryDone({ left_min: 360 }), null);
  assert.equal(dryDone({ left_min: 0, set_hours: 12 }), null);
  assert.equal(dryDone(undefined), null);
});

test('temperatures and names', () => {
  assert.deepEqual(tempsOf({ chamber: 27, bed: 0, nozzle_right: 30, nozzle_left: 31 }), [['nozzle_left', 31], ['nozzle_right', 30], ['bed', 0], ['chamber', 27]]);
  assert.deepEqual(tempsOf({ nozzle: 220 }), [['nozzle', 220]]);
  assert.deepEqual(tempsOf(undefined), []);
  assert.equal(unitName(0), 'AMS 1');
  assert.equal(unitName(128), 'AMS HT 1');
});
