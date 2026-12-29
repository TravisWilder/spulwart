// Tests for the drying of spools. Made-up data only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { GROUPS, UNDATED, dayOf, dryAge, dryState, dryText, groupOf, isUndated, unixOf, validLimits } from '../src/lib/care.js';
import { parseFilter } from '../src/lib/filter.js';

const DAY = 86400, NOW = 1767600000;

test('groups', () => {
  for (const [m, g] of [['PLA', 'pla'], ['PLA+', 'pla'], ['', 'pla'], [undefined, 'pla'], ['Holz', 'pla'], ['PA-CF', 'nylon'], ['PAHT-CF', 'nylon'], ['PPA-CF', 'nylon'],
    ['pva', 'nylon'], ['PETG', 'petg'], ['PCTG', 'petg'], ['PC', 'petg'], ['TPU', 'petg'], ['ABS', 'abs'], ['ASA', 'abs'], ['PPS-CF', 'abs'], ['PP', 'abs']]) {
    assert.equal(groupOf(m), g, m);
  }
});

test('days, dry air counts by a quarter', () => {
  assert.equal(dryAge({}, NOW), null);
  assert.deepEqual(dryAge({ dried: NOW - 40 * DAY }, NOW), { days: 40, counted: 40 });
  assert.deepEqual(dryAge({ dried: NOW - 40 * DAY, kept_min: 20 * 1440 }, NOW), { days: 40, counted: 25 });
  assert.deepEqual(dryAge({ dried: NOW - 40 * DAY, kept_min: 20 * 1440, dry_from: NOW - 20 * DAY }, NOW), { days: 40, counted: 10 });
  assert.deepEqual(dryAge({ dried: NOW - 4 * DAY, kept_min: 90 * 1440 }, NOW), { days: 4, counted: 1 });
  assert.deepEqual(dryAge({ dried: NOW + 100 }, NOW), { days: 0, counted: 0 });   // the browser's clock is behind
});

test('state by material and limits', () => {
  const s = (material, days, more = {}) => ({ material, dried: NOW - days * DAY, ...more });
  assert.equal(dryState(s('PLA', 89), null, NOW), 'ok');
  assert.equal(dryState(s('PLA', 90), null, NOW), 'soon');
  assert.equal(dryState(s('PLA', 180), null, NOW), 'due');
  assert.equal(dryState(s('PA-CF', 14), null, NOW), 'due');
  assert.equal(dryState(s('PA-CF', 14), validLimits({ nylon: [20, 40] }), NOW), 'ok');
  assert.equal(dryState({ material: 'PLA' }, null, NOW), '');
  assert.equal(dryState(s('PLA', 500, { archived: true }), null, NOW), '');
  assert.equal(dryState(s('PLA', 500, { count: 3 }), null, NOW), '');
});

test('without a date: the number and the filter behind it mean the same spools', () => {
  const list = [{ id: 1, dried: NOW }, { id: 2 }, { id: 3, dried: 0 }, { id: 4, count: 3 }, { id: 5, count: 1 }, { id: 6, dried: NOW, count: 2 }];
  assert.deepEqual(list.filter(isUndated).map((s) => s.id), [2, 3, 5]);
  assert.equal(isUndated({ archived: true }), false);
  for (const q of Object.values(UNDATED)) {
    const f = parseFilter(q);
    assert.deepEqual(f.errors, [], q);
    assert.deepEqual(list.filter((s) => f.test(s)).map((s) => s.id), [2, 3, 5], q);
  }
});

test('stored limits', () => {
  assert.deepEqual(validLimits(undefined), GROUPS);
  assert.deepEqual(validLimits({ pla: [10, 20], petg: [30, 10], abs: [0, 5], nylon: 'x' }), { ...GROUPS, pla: [10, 20] });
  assert.deepEqual(validLimits({ pla: ['10', '10'] }).pla, [10, 10]);
});

test('text and date field', () => {
  const t = (k, v) => k + (v ? `(${v.n})` : '');
  assert.equal(dryText({}, t, NOW), 'care_never');
  assert.equal(dryText({ dried: NOW - 100 }, t, NOW), 'care_today');
  assert.equal(dryText({ dried: NOW - DAY }, t, NOW), 'care_day(1)');
  assert.equal(dryText({ dried: NOW - 8 * DAY, dry_from: NOW - 8 * DAY }, t, NOW), 'care_days(8), care_counts(2)');
  assert.equal(dayOf(0), '');
  assert.equal(dayOf(unixOf('2026-01-02', NOW)), '2026-01-02');
  assert.equal(unixOf('2099-01-01', NOW), NOW);
  assert.equal(unixOf('', NOW), 0);
});
