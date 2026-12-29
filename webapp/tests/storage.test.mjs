// Tests for the storage helpers (made-up data only).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { parseFilter } from '../src/lib/filter.js';
import { placeText } from '../src/lib/spools.js';
import { sameName, spoolsAt, freePlaces, ranges, whereIs, slotMap, alphabetical, fits, firstFit,
  treeOf, leavesOf, isGroup, takesOthers, shortName, columnsOf, rowsOf, parentAt, step, dragTo } from '../src/lib/storage.js';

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

// "A B1 C2": names with their depth, 0 left out
const rows = (text) => text.split(' ').map((x) => ({ name: x[0], depth: Number(x.slice(1) || 0) }));
const text = (list) => list && list.map((r) => r.name + (r.depth || '')).join(' ');
const any = () => true, none = () => false;

test('order of the locations', () => {
  const move = (list, i, way, takes = any) => text(step(rows(list), i, way, takes));
  // Past the neighbour, with everything below
  assert.equal(move('A B C', 0, 'down'), 'B A C');
  assert.equal(move('A B1 C D1', 0, 'down'), 'C D1 A B1');
  assert.equal(move('A B1 C D1', 2, 'up'), 'C D1 A B1');
  assert.equal(move('A B1 C1', 2, 'up'), 'A C1 B1');
  for (const [i, way] of [[0, 'up'], [1, 'up'], [2, 'down'], [3, 'down']]) assert.equal(move('A B1 C1 D', i, way), null, `${i} ${way}`);
  // Into the one before it, and out behind the one it is in
  assert.equal(move('A B C1', 1, 'in'), 'A B1 C2');
  assert.equal(move('A B1 C', 2, 'in', none), 'A B1 C1');   // A has others in it already
  assert.equal(move('A B', 1, 'in', none), null);           // spools lie in A
  assert.equal(move('A B1', 1, 'in'), null);                // nothing before it in A
  assert.equal(move('A B1 C2 D1', 1, 'out'), 'A D1 B C1');
  assert.equal(move('A', 0, 'out'), null);
  assert.equal(move('A B1 C2 D3 E4 F G1', 5, 'in'), 'A B1 C2 D3 E4 F1 G2');
  assert.equal(move('A B C1 D2 E3 F4 G5', 1, 'in'), null);  // too deep
  const list = rows('Z b D1 C1 A');
  assert.equal(text(alphabetical(list)), 'A b C1 D1 Z');    // within each location
  assert.equal(text(list), 'Z b D1 C1 A');                  // the list itself stays as it is
  const names = (l) => alphabetical(l.map((name) => ({ name, depth: 0 }))).map((r) => r.name);
  assert.deepEqual(names(['regal 10', 'Kiste', 'Regal 2', 'Ablage']), ['Ablage', 'Kiste', 'Regal 2', 'regal 10']);
});

test('dragging a location', () => {
  const drag = (list, i, over, depth, takes = any) => text(dragTo(rows(list), i, over, depth, takes));
  assert.equal(drag('A B C', 0, 2, 0), 'B C A');
  assert.equal(drag('A B C', 2, 0, 0), 'C A B');
  assert.equal(drag('A B C', 2, 0, 3), 'C A B');            // nothing before it that it could be in
  assert.equal(drag('A B C', 1, 1, 5), 'A B1 C');           // only sideways: into A, not deeper
  assert.equal(drag('A B C', 1, 1, 1, none), 'A B C');
  assert.equal(drag('A B1 C1 D', 3, 1, 0), 'A D1 B1 C1');   // between A and what is in it: into A as well
  assert.equal(drag('A B1 C1 D E1', 3, 2, 1, none), 'A B1 D1 E2 C1');
  assert.equal(drag('A B1 C D1', 0, 2, 0), 'C A1 B2 D1');   // between C and what is in it: into C as well
  assert.equal(drag('A B1 C D1', 0, 3, 0), 'C D1 A B1');
  assert.equal(drag('A B1 C D1', 0, 0, 0), 'A B1 C D1');
  assert.equal(drag('A B1 C2 D3 E4 F5 G H1', 6, 5, 9), 'A B1 C2 D3 E4 F5 G H1');   // too deep there: stays
});

test('locations within each other', () => {
  const list = [{ name: 'Keller' }, { name: 'Keller Regal', parent: 'keller', columns: 2 }, { name: 'Keller Regal links', parent: 'Keller Regal', count: 2 },
    { name: 'Keller Regal rechts', parent: 'Keller Regal', count: 0 }, { name: 'Tisch', parent: 'weg', count: 1 }];
  const tree = treeOf(list);
  assert.equal(text(rowsOf(tree).map((r) => ({ ...r, name: r.name.at(-1) }))), 'r l1 s2 s2 h');
  assert.deepEqual(rowsOf(tree).map((_, i) => parentAt(rowsOf(tree), i)), [-1, 0, 1, 1, -1]);
  assert.deepEqual(leavesOf(list).map((l) => l.name), ['Keller Regal links', 'Keller Regal rechts', 'Tisch']);
  assert.ok(isGroup(list, 'KELLER') && !isGroup(list, 'Tisch') && !isGroup(list, ''));
  assert.deepEqual(list.map((l) => takesOthers(list, l)), [true, true, false, true, false]);
  assert.deepEqual(treeOf([]), []);
  // Next to each other as on the shelf
  const kids = (n, deep = false) => ({ l: {}, kids: Array.from({ length: n }, () => ({ l: {}, kids: deep ? [{}] : [] })) });
  assert.deepEqual([1, 2, 3, 4, 5].map((n) => columnsOf(kids(n))), [0, 2, 3, 4, 0]);
  assert.equal(columnsOf(kids(3, true)), 0);
  assert.equal(columnsOf({ l: { columns: 3 }, kids: kids(12).kids }), 3);
});

test('what the location above says already is left out', () => {
  assert.equal(shortName('Keller Regal oben links', 'keller regal oben'), 'links');
  assert.equal(shortName('Regal-A / 3', 'Regal-A'), '3');
  assert.equal(shortName('Regal 10', 'Regal 1'), 'Regal 10');   // not in the middle of a word
  assert.equal(shortName('Keller', 'Keller'), 'Keller');
  assert.equal(shortName('Kiste', 'Keller'), 'Kiste');
  assert.equal(shortName('Kiste', undefined), 'Kiste');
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
