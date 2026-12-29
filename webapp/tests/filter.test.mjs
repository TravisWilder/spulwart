// Tests for filters, columns and charts. Made-up data only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { parseFilter, colorFamily, quote } from '../src/lib/filter.js';
import { sortSpools, validColumns, validSort, DEFAULT_COLUMNS } from '../src/lib/columns.js';
import { chartRows, validCharts, DEFAULT_CHARTS } from '../src/lib/dashboard.js';

const spools = [
  { id: 1, material: 'PLA', subtype: 'Matt', brand: 'Beispiel', color_name: 'Kirsche', colors: ['#c01020'], remaining_g: 800, label_g: 1000, location: 'Regal A', place: 3, tag: '04a1', note: '', created: 1767225600 },
  { id: 2, material: 'PETG', brand: 'Muster Marke', color_name: 'Blau', colors: ['#2040d0'], remaining_g: 120, label_g: 1000, location: '', tag: '', note: 'für Halter', weigh_needed: true, printed_g: 400 },
  { id: 3, material: 'PLA', brand: 'Muster Marke', color_name: '', colors: ['#101010', '#ffffff'], remaining_g: -1, label_g: -1, location: 'Regal A', tag: '', note: '', td: 2.5, out: true },
  { id: 4, material: 'PLA-CF', brand: 'Beispiel', color_name: '', colors: ['#808080'], remaining_g: 750, label_g: 750, count: 4, location: 'Keller', tag: '', note: '' },
  { id: 5, material: 'ABS', brand: '', color_name: '', colors: ['#00aa00'], remaining_g: 0, label_g: 1000, location: '', tag: '', note: '', archived: true },
];
const ctx = { slots: { 2: 'A2' }, low: 150 };
const ids = (q) => spools.filter((s) => parseFilter(q).test(s, ctx)).map((s) => s.id);

test('words and fields', () => {
  assert.deepEqual(ids(''), [1, 2, 3, 4, 5]);
  assert.deepEqual(ids('pla muster'), [3]);
  assert.deepEqual(ids('material:pla'), [1, 3, 4]);
  assert.deepEqual(ids('material=pla'), [1, 3]);
  assert.deepEqual(ids('material=PETG,ABS'), [2, 5]);
  assert.deepEqual(ids('marke:"muster marke" -petg'), [3]);
  assert.deepEqual(ids('"für halter"'), [2]);
  assert.deepEqual(ids('!brand:Beispiel'), [2, 3, 5]);
  assert.deepEqual(ids('fach:a2'), [2]);
});

test('numbers, units, dates', () => {
  assert.deepEqual(ids('rest<200g'), [2, 5]);
  assert.deepEqual(ids('rest >= 0,75kg'), [1, 4]);
  assert.deepEqual(ids('td=2,5'), [3]);
  assert.deepEqual(ids('anzahl>1'), [4]);
  assert.deepEqual(ids('nr:3'), [3]);
  assert.deepEqual(ids('angelegt>2025-12-01'), [1]);
  assert.deepEqual(ids('angelegt<01.12.2025'), []);
});

test('days since a date, damp spools', () => {
  const DAY = 86400, now = 1800000000;
  const list = [{ id: 1, material: 'PA', dried: now - 8 * DAY, used_at: now - DAY }, { id: 2, material: 'PLA', dried: now - 8 * DAY }, { id: 3, material: 'PA' }];
  const found = (q, c = {}) => list.filter((s) => parseFilter(q).test(s, { now, ...c })).map((s) => s.id);
  assert.deepEqual(found('getrocknet>7t'), [1, 2]);
  assert.deepEqual(found('dried>8d'), []);
  assert.deepEqual(found('dried=8d'), [1, 2]);
  assert.deepEqual(found('benutzt<2t'), [1]);
  assert.deepEqual(found('lastused>=1d'), [1]);
  assert.deepEqual(found('-hat:getrocknet'), [3]);
  assert.deepEqual(found('ist:feucht'), [1]);
  assert.deepEqual(found('is:damp', { care: { nylon: [20, 30], petg: [1, 2], abs: [1, 2], pla: [5, 9] } }), [2]);
  assert.deepEqual(parseFilter('getrocknet>xt').errors.length, 1);
});

test('flags and hues', () => {
  assert.deepEqual(ids('ist:wiegen'), [2]);
  assert.deepEqual(ids('ist:wenig -ist:aufgebraucht'), [2]);
  assert.deepEqual(ids('is:out'), [3]);
  // "ort" is where the spool is right now, as in the column: 2 lies in slot A2. "lagerort" is where it belongs.
  assert.deepEqual(ids('ort:a2'), [2]);
  assert.deepEqual(ids('a2'), [2]);
  assert.deepEqual(ids('ohne:ort'), [5]);
  assert.deepEqual(ids('ohne:lagerort'), [2, 5]);
  assert.deepEqual(ids('hat:tag'), [1]);
  assert.deepEqual(ids('farbe:rot'), [1]);
  assert.deepEqual(ids('farbe:schwarz,grau'), [3, 4]);
  for (const [hex, family] of [['#000000', 'black'], ['#ffffff', 'white'], ['#808080', 'grey'], ['#ff8000', 'orange'], ['#ffe000', 'yellow'], ['#7a4a20', 'brown'],
    ['#00c0c0', 'cyan'], ['#8020c0', 'purple'], ['#ff80c0', 'pink'], ['#d00000', 'red']]) assert.equal(colorFamily(hex), family, hex);
});

test('faulty parts are reported and do not count', () => {
  const f = parseFilter('pla foo:bar rest<viel ist:quatsch marke<3 rest:');
  assert.deepEqual(f.errors.map((e) => e.key), ['flt_unknown', 'flt_not_number', 'flt_unknown', 'flt_text_field', 'flt_no_value']);
  assert.equal(f.test(spools[0], ctx), true);
  assert.deepEqual(parseFilter('constructor:x').errors.length, 1);
});

test('columns and sorting', () => {
  assert.deepEqual(validColumns(undefined), DEFAULT_COLUMNS);
  assert.deepEqual(validColumns(['note', 'material', 'quatsch', 'note']), ['material', 'note']);
  assert.deepEqual(sortSpools(spools, { key: 'remaining_g', dir: 1 }).map((s) => s.id), [5, 2, 4, 1, 3]);   // unknown at the end
  assert.deepEqual(sortSpools(spools, { key: 'remaining_g', dir: -1 }).map((s) => s.id), [1, 4, 2, 5, 3]);
  // One column for where the spool is: its slot (2), otherwise its storage location; that alone is a column of its own.
  assert.deepEqual(sortSpools(spools, { key: 'location', dir: 1 }, ctx.slots).map((s) => s.id), [2, 4, 1, 3, 5]);
  const moved = [{ ...spools[0], id: 6 }, ...spools];   // belongs to "Regal A", lies in slot A1
  assert.deepEqual(sortSpools(moved, { key: 'location', dir: 1 }, { 2: 'A2', 6: 'A1' }).map((s) => s.id), [6, 2, 4, 1, 3, 5]);
  assert.deepEqual(sortSpools(moved, { key: 'storage', dir: 1 }, { 2: 'A2', 6: 'A1' }).map((s) => s.id), [4, 1, 3, 6, 2, 5]);
  // Saved by an older version with both columns, sorted by the slot
  assert.deepEqual(validColumns(['material', 'location', 'slot']), ['material', 'location']);
  assert.deepEqual([validSort({ key: 'slot', dir: -1 }), validSort({ key: 'brand' }), validSort(undefined)],
    [{ key: 'location', dir: -1 }, { key: 'brand', dir: 1 }, { key: 'id', dir: 1 }]);
});

test('charts', () => {
  const rows = chartRows(spools, { field: 'brand', measure: 'left' }, ctx);
  assert.deepEqual(rows.map((r) => [r.key, r.count, r.value]), [['Beispiel', 5, 3800], ['Muster Marke', 2, 120]]);   // stock counts 4 times, used-up spools do not count
  for (const r of rows) assert.equal(ids(r.q).filter((i) => i !== 5).length > 0, true);
  assert.deepEqual(ids(rows[1].q), [2, 3]);
  assert.deepEqual(chartRows(spools, { field: 'location', measure: 'count' }, ctx).map((r) => [r.key, r.count]), [['Keller', 4], ['Regal A', 2], ['', 1]]);
  assert.deepEqual(chartRows(spools, { field: 'location', measure: 'count' }, { slots: { 1: 'A1' } }).map((r) => r.q), ['storage=Keller', 'storage="Regal A"', 'no:storage']);
  assert.deepEqual(chartRows(spools, { field: 'color', measure: 'count' }, ctx).map((r) => r.key), ['grey', 'blue', 'multi', 'red']);
  const top = chartRows(spools, { field: 'material', measure: 'count', top: 1 }, ctx);
  assert.deepEqual([top.length, top[1].rest, top[1].n, top[1].count], [2, true, 2, 3]);
  assert.deepEqual(validCharts(undefined), DEFAULT_CHARTS);
  assert.deepEqual(validCharts([{ field: 'x', measure: 'left' }, { field: 'brand', measure: 'count', q: 'pla', top: 3.7, extra: 1 }]), [{ field: 'brand', measure: 'count', q: 'pla', top: 3 }]);
  assert.equal(quote('a b'), '"a b"');
});
