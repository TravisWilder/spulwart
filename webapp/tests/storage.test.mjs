// Tests for the storage helpers (made-up data only).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { sameName, spoolsAt, freePlaces, ranges, whereIs, slotMap } from '../src/lib/storage.js';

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
  assert.deepEqual(whereIs({ location: 'X', out: true }, 'AMS 1-2'), { kind: 'ams', slot: 'AMS 1-2' });
  assert.equal(whereIs({ location: 'X', out: true }).kind, 'out');
  assert.equal(whereIs({ location: '', out: true }).kind, 'none');   // without a location there is nowhere to return to
  assert.equal(whereIs({ location: 'X' }).kind, 'stored');
  assert.equal(whereIs({ location: '' }).kind, 'none');
});

test('slots from /api/ams', () => {
  const ams = {
    units: [], external: [],
    assigned: [{ slot: 0, name: 'P1 AMS 1-1', spool_id: 7 }, { slot: 16, name: 'P2 AMS 1-1', spool_id: 9 }],
  };
  assert.deepEqual(slotMap(ams), { 7: 'P1 AMS 1-1', 9: 'P2 AMS 1-1' });
  assert.deepEqual(slotMap(null), {});
});
