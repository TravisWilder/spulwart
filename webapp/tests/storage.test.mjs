// Tests for the storage helpers (made-up data only).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { parseFilter } from '../src/lib/filter.js';
import { placeText } from '../src/lib/spools.js';
import { sameName, spoolsAt, freePlaces, ranges, whereIs, slotMap, moved, alphabetical, fits, firstFit } from '../src/lib/storage.js';

const spools = [
  { id: 1, location: 'Regal A', place: 2 },
  { id: 2, location: 'regal a', place: 0 },
  { id: 3, location: 'Regal A', place: 1 },
  { id: 4, location: 'Regal A', place: 3, archived: true },
  { id: 5, location: 'Kiste', place: 0 },
];

test('names regardless of upper and lower case', () => {
  assert.ok(sameName('Regal A', 'REGAL a'));
  assert.ok(!sameName('Regal A', 'Regal B'));
  assert.ok(!sameName('', ''));
  assert.ok(!sameName('Regal', undefined));
  assert.ok(!sameName('Büro', 'BÜRO'));   // as on the device: case is ignored for ASCII only
});

test('spools of a location by place, without archived ones', () => {
  assert.deepEqual(spoolsAt(spools, 'Regal A').map((s) => s.id), [3, 1, 2]);
  assert.deepEqual(spoolsAt(spools, 'nix'), []);
});

test('a stock takes one place per spool', () => {
  const loc = { name: 'Regal', places: 8 };
  const list = [{ id: 1, location: 'Regal', place: 2, count: 3 }, { id: 2, location: 'Regal', place: 7, count: 4 }, { id: 3, location: 'Regal', place: 0, count: 2 },
    { id: 4, location: 'Regal', place: 12, count: 2 }];   // reaches beyond the last place, or lies there: places were taken away later
  const free = freePlaces(loc, list);
  assert.deepEqual(free, [1, 5, 6]);
  assert.deepEqual(freePlaces(loc, list, 1), [1, 2, 3, 4, 5, 6]);
  assert.ok(fits(free, 5, 2) && !fits(free, 6, 2) && !fits(free, 1, 2) && fits(free, 1));
  assert.deepEqual([firstFit(free), firstFit(free, 2), firstFit(free, 3), firstFit([], 1)], [1, 5, 0, 0]);
  assert.deepEqual(list.map(placeText), ['2–4', '7–10', '', '12–13']);
  assert.equal(placeText({ place: 3 }), '3');
  const at = (q) => list.filter((s) => parseFilter(q).test(s)).map((s) => s.id);
  assert.deepEqual([at('platz:4'), at('platz=2'), at('place:5'), at('platz>6'), at('ohne:platz')], [[1], [1], [], [2, 4], [3]]);
});

test('order of the locations', () => {
  const list = ['A', 'B', 'C', 'D'];
  assert.deepEqual(moved(list, 0, 1), ['B', 'A', 'C', 'D']);
  assert.deepEqual(moved(list, 3, 0), ['D', 'A', 'B', 'C']);
  assert.deepEqual(moved(list, 0, 3), ['B', 'C', 'D', 'A']);
  assert.deepEqual(moved(list, 0, -1), list);   // already at the end
  assert.deepEqual(moved(list, 3, 4), list);
  assert.deepEqual(alphabetical(['regal 10', 'Kiste', 'Regal 2', 'Ablage']), ['Ablage', 'Kiste', 'Regal 2', 'regal 10']);
  assert.deepEqual(list, ['A', 'B', 'C', 'D']);   // the list itself stays as it is
});

test('free places', () => {
  const loc = { name: 'Regal A', places: 5 };
  assert.deepEqual(freePlaces(loc, spools), [3, 4, 5]);   // place 3 only has an archived one
  assert.deepEqual(freePlaces(loc, spools, 1), [2, 3, 4, 5]);   // own place counts as free
  assert.deepEqual(freePlaces({ name: 'Kiste', places: 0 }, spools), []);
  assert.deepEqual(freePlaces(null, spools), []);
});

test('ranges', () => {
  assert.equal(ranges([1, 2, 5, 6, 7, 8, 9, 12]), '1, 2, 5–9, 12');
  assert.equal(ranges([3]), '3');
  assert.equal(ranges([]), '');
});

test('where is the spool', () => {
  assert.deepEqual(whereIs({ location: 'X', out: true }, 'A2'), { kind: 'ams', slot: 'A2' });
  assert.equal(whereIs({ location: 'X', out: true }).kind, 'out');
  assert.equal(whereIs({ location: '', out: true }).kind, 'none');   // without a location there is nowhere to return to
  assert.equal(whereIs({ location: 'X' }).kind, 'stored');
  assert.equal(whereIs({ location: '' }).kind, 'none');
});

test('slots from /api/ams', () => {
  const ams = {
    units: [], external: [],
    assigned: [{ slot: 0, name: 'P1 A1', spool_id: 7 }, { slot: 16, name: 'P2 A1', spool_id: 9 }],
  };
  assert.deepEqual(slotMap(ams), { 7: 'P1 A1', 9: 'P2 A1' });
  assert.deepEqual(slotMap(null), {});
});
