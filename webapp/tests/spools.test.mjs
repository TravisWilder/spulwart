// Tests for color, empty weight suggestion and CSV. Made-up data only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { allTags, swatch, suggestEmpty, fillGroups, fullSpoolEmpty, surelyFull, couldBeEmpty, csvField, parsePrice, toCsv, validCurrency, worthOf, CSV_COLUMNS, spoolFromTag, materialFits, choicesForSlot } from '../src/lib/spools.js';

test('color swatch: opaque or translucent', () => {
  assert.equal(swatch({ colors: ['#ff0000'] }, 0), '#ff0000');
  assert.match(swatch({ colors: ['#ff0000'], alpha: [8] }, 0), /^linear-gradient\(#ff000008,/);
});

test('all tags', () => {
  assert.deepEqual(allTags({ tag: '', tags: undefined }), []);
  assert.deepEqual(allTags({ tag: '04a1', tags: ['04b1'] }), ['04a1', '04b1']);
});

test('empty weight from own spools', () => {
  const s = (id, brand, label_g, empty_g) => ({ id, brand, label_g, empty_g });
  const list = [s(1, 'Marke A', 1000, 250), s(2, 'marke a ', 1000, 245), s(3, 'Marke A', 1000, 250), s(4, 'Marke A', 750, 180), s(5, 'B', 1000, 200), s(6, 'Marke A', 1000, -1)];
  assert.deepEqual(suggestEmpty(list, 'Marke A', '1000'), { grams: 250, count: 3, measured: false, estimated: false, id: 1 });
  assert.deepEqual(suggestEmpty(list, 'Marke A', 1000, 1), { grams: 250, count: 2, measured: false, estimated: false, id: 3 });   // tie: the middle one
  assert.equal(suggestEmpty(list, 'C', 1000), null);
  assert.equal(suggestEmpty(list, '', 1000), null);
  assert.equal(suggestEmpty(list, 'Marke A', ''), null);
  // A spool weighed empty counts more than entered values.
  assert.deepEqual(suggestEmpty([...list, { ...s(7, 'Marke A', 1000, 163), gross_g: 163 }], 'Marke A', 1000), { grams: 163, count: 1, measured: true, estimated: false, id: 7 });
  // An estimate only if there is nothing else.
  const guess = { ...s(8, 'D', 1000, 190), empty_est: true };
  assert.deepEqual(suggestEmpty([guess], 'D', 1000), { grams: 190, count: 1, measured: false, estimated: true, id: 8 });
  assert.equal(suggestEmpty([guess, s(9, 'D', 1000, 171)], 'D', 1000).grams, 171);
});

test('empty weight for the rest of the brand', () => {
  const s = (id, gross_g, empty_g, more = {}) => ({ id, brand: 'Marke C', label_g: 1000, gross_g, empty_g, ...more });
  const open = [s(1, 612, -1), s(2, 700, 190, { empty_est: true }), s(3, -1, -1), s(4, 612, -1, { label_g: 750 }), s(5, 612, -1, { archived: true }), s(6, 160, -1)];
  assert.deepEqual(fillGroups([s(1, 612, -1)]), []);
  assert.deepEqual(fillGroups(open), [{ key: 'marke c|1000|190', brand: 'Marke C', label: 1000, ids: [1], grams: 190, estimated: true, from: 2 }]);
  assert.deepEqual(fillGroups([...open, s(7, 1171, 171)]), [{ key: 'marke c|1000|171', brand: 'Marke C', label: 1000, ids: [1, 2], grams: 171, estimated: false, from: 7 }]);
});

test('empty weight of a new full spool', () => {
  assert.equal(fullSpoolEmpty(1172, 1000, null), 172);
  assert.equal(fullSpoolEmpty(1172, 1000, { grams: 163 }), 172);
  assert.equal(fullSpoolEmpty(1172, 1000, { grams: 250 }), null);   // does not match the user's own spools
  for (const [g, l] of [[1060, 1000], [700, 1000], [1451, 1000], [NaN, 1000], [1172, NaN], [1172, 0]]) assert.equal(fullSpoolEmpty(g, l, null), null);
  assert.equal(fullSpoolEmpty(1172, 1000, { grams: 250, estimated: true }), 172);   // an estimate proves nothing
  assert.ok(surelyFull(172, { grams: 163 }) && !surelyFull(174, { grams: 163 }) && !surelyFull(172, null) && !surelyFull(null, { grams: 163 }));
  assert.ok(!surelyFull(172, { grams: 172, estimated: true }));
  assert.equal(fullSpoolEmpty(314, 250, null), 64);
  assert.ok(couldBeEmpty(163, 1000) && !couldBeEmpty(12, 1000) && !couldBeEmpty(640, 1000) && couldBeEmpty(163, NaN));
});

test('CSV fields', () => {
  assert.equal(csvField('a;b'), '"a;b"');
  assert.equal(csvField('sagt "ja"'), '"sagt ""ja"""');
  assert.equal(csvField('=1+1'), "'=1+1");
  assert.equal(csvField('-20 °C'), "'-20 °C");
  assert.equal(csvField(1.5, true), '1,5');
  assert.equal(csvField(1.5, false), '1.5');
  assert.equal(csvField(null), '');
});

test('CSV file', () => {
  const spool = { id: 7, material: 'PLA', subtype: '', brand: 'A;B', color_name: '', colors: ['#ff0000', '#00ff00'], alpha: [128, 255], td: 1.25,
    label_g: 1000, empty_g: -1, gross_g: -1, price: 24.9, remaining_g: 990, used_g: 10.5, printed_g: 10.5, tag: '04a1', tags: ['04b1'], note: '', dried: 1700100000, used_at: 1700200000, created: 1700000000 };
  const csv = toCsv([spool], { title: (k) => k, slots: { 7: '1-2' }, comma: true });
  assert.equal(csv.charCodeAt(0), 0xfeff);
  const [head, line] = csv.slice(1).trimEnd().split('\r\n');
  assert.equal(head.split(';').length, CSV_COLUMNS.length);
  assert.equal(line, '7;1;PLA;;"A;B";;#ff000080 #00ff00;1,25;1000;;;24,9;990;10,5;10,5;;;;;;;1-2;04a1 04b1;;2023-11-16;2023-11-17;2023-11-14;0');
});

test('price', () => {
  assert.equal(worthOf({ price: 20, label_g: 1000, remaining_g: 250 }), 5);
  assert.equal(worthOf({ price: 20, label_g: 1000, remaining_g: 1000, count: 3 }), 60);
  assert.equal(worthOf({ price: 20, label_g: 1000, remaining_g: 1015 }), 20);   // slightly more than on the label
  for (const s of [{ label_g: 1000, remaining_g: 5 }, { price: 20, label_g: 0, remaining_g: 5 }, { price: 20, label_g: 1000, remaining_g: -1 }]) assert.equal(worthOf(s), 0);
  assert.deepEqual(['19,90', ' 20 ', '1.5', '', 'abc', '1,234', '-3', undefined].map(parsePrice), [19.9, 20, 1.5, null, null, null, null, null]);
  assert.deepEqual([undefined, '  ', 'CHF ', 'zu lang gewählt', 7].map(validCurrency), ['€', '€', 'CHF', 'zu la', '€']);
});

test('new spool from the details of a tag', () => {
  const s = spoolFromTag('04a1', { format: 'bambu', material: 'PLA', colors: ['#112233'], label_g: 1000, bambu: 'A0A1', url: 'x' });
  assert.deepEqual(s, { tag: '04a1', material: 'PLA', colors: ['#112233'], label_g: 1000, bambu: 'A0A1' });
});

test('choice for a slot: same order as on the display', () => {
  assert.ok(materialFits('PLA', 'PLA+') && materialFits('abs', 'ABS') && materialFits('', 'PETG'));
  assert.ok(!materialFits('PLA', 'PETG'));
  const s = (id, material, color, more) => ({ id, material, colors: [color], ...more });
  const spools = [
    s(1, 'PETG', '#000000'), s(2, 'ABS', '#ffffff'), s(3, 'ABS', '#ffdd00'), s(4, 'ABS', '#ffee00'),
    s(5, 'ABS', '#ffdd00', { archived: true }), s(6, 'ABS', '#ffdd00', { count: 3 }), s(7, 'ABS', '#ffdd00'), s(8, 'ABS'),
  ];
  delete spools[7].colors;
  const tray = { loaded: true, material: 'ABS', color: '#ffdd00', spool: { id: 7 } };
  const ids = (t, slots = {}) => choicesForSlot(spools, t, slots).map((c) => c.spool.id);
  assert.deepEqual(ids(tray), [3, 4, 2, 8, 1]);
  assert.deepEqual(ids(tray, { 3: 'A1' }), [4, 2, 8, 3, 1]);
  assert.deepEqual(ids({ ...tray, bambu: { offer: true, candidates: [2] } }), [2, 3, 4, 8, 1]);
  assert.deepEqual(ids({ loaded: false, spool: null }), [8, 7, 4, 3, 2, 1]);   // nothing to compare with: the newest first
  // Just added: at the top, unless the material differs or it is in a slot already.
  const at = (created, id = 2, slots = {}) => choicesForSlot(spools.map((x) => (x.id === id ? { ...x, created } : x)), tray, slots, 2000000).map((c) => c.spool.id);
  assert.deepEqual(at(2000000 - 60), [2, 3, 4, 8, 1]);
  assert.deepEqual(at(2000000 - 86400), [3, 4, 2, 8, 1]);
  assert.deepEqual(at(2000000 - 60, 1), [3, 4, 2, 8, 1]);
  assert.deepEqual(at(2000000 - 60, 2, { 2: 'A1' }), [3, 4, 8, 2, 1]);
  assert.equal(choicesForSlot(spools, tray, {}).find((c) => c.spool.id === 1).fits, false);
});
