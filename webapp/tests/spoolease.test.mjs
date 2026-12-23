// Tests for the SpoolEase import. Made-up data only.
// Run with: docker/run.sh webtest
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { convert, parseCsvLine, decodeF32, clipUtf8, locationText, toJsonl } from '../src/lib/spoolease.js';

const labels = { rack: 'Rack', bay: 'Bay', shelf: 'Shelf', position: 'Pos', container: 'Box' };
const storcfg = JSON.stringify({ rack_config: {
  1: { name: 'Basement', num_bays: 3, num_shelves: 0, num_positions: 0, num_containers: 0 },
  2: { name: 'Desk', num_bays: 1, num_shelves: 2, num_positions: 0, num_containers: 0 },
} });

// float32 LE -> Base64 without padding (counterpart of decodeF32).
function f32(v) {
  const d = new DataView(new ArrayBuffer(4));
  d.setFloat32(0, v, true);
  return btoa(String.fromCharCode(...new Uint8Array(d.buffer))).replace(/=+$/, '');
}

function row(o) {
  const f = new Array(24).fill('');
  Object.assign(f, o);
  return f.join(',');
}

test('CSV with quotes', () => {
  assert.deepEqual(parseCsvLine('a,"b,c",d'), ['a', 'b,c', 'd']);
  assert.deepEqual(parseCsvLine('"x ""y""",,'), ['x "y"', '', '']);
  assert.deepEqual(parseCsvLine(''), ['']);
});

test('float32 Base64', () => {
  assert.equal(decodeF32(''), 0);
  assert.ok(Math.abs(decodeF32(f32(35.39)) - 35.39) < 1e-4);
  assert.ok(Number.isNaN(decodeF32('AAAA')));
});

test('shorten UTF-8', () => {
  assert.equal(clipUtf8('Grün', 4), 'Grü');
  assert.equal(clipUtf8('Grün', 3), 'Gr');
  assert.equal(clipUtf8('abc', 10), 'abc');
});

test('location details', () => {
  const racks = JSON.parse(storcfg).rack_config;
  assert.equal(locationText('#R:1/B:2', racks, labels), 'Basement / Bay 2');
  assert.equal(locationText('#R:2/B:1/S:2', racks, labels), 'Desk / Shelf 2');
  assert.equal(locationText('#R:9/B:1', racks, labels), 'Rack 9 / Bay 1');
  assert.equal(locationText('Drawer', racks, labels), 'Drawer');
});

test('converting a database', () => {
  const db = [
    row({ 0: '1', 1: '04AABBCCDDEE01', 2: 'PLA', 4: 'Red', 5: 'FF0000FF;00FF00FF', 7: 'BrandA', 8: '1000', 9: '200', 11: '900', 13: '1700000000', 17: f32(50.4), 21: '#R:1/B:2' }),
    row({ 0: '2', 2: 'PETG', 6: 'line1\\nline2 \\\\ x', 7: 'BrandB', 8: '750', 10: '950', 11: '600', 13: '1700000100', 22: 'Shelf X', 23: '2' }),
    row({ 0: '3', 2: '', 7: 'NoMaterial' }),
    '------------',
    '',
    row({ 0: '4', 2: 'ABS', 8: '1000', 13: '1700000200' }),
    row({ 0: '1', 1: '04AABBCCDDEE01', 2: 'PLA', 4: 'Red', 5: 'FF0000FF', 7: 'BrandA', 8: '1000', 9: '200', 11: '880', 13: '1700000000', 21: '#R:2/B:1' }),
  ].join('\r\n') + '\r\n';

  const r = convert({ db, dbm: '{"version":"1.1.0"}', storcfg, labels });
  assert.equal(r.version_ok, true);
  assert.deepEqual(r.skipped, [{ id: '3', reason: 'no_material' }]);
  assert.equal(r.spools.length, 4);  // 1, 2 (twice), 4

  const [a, b1, b2, d] = r.spools;
  // The later line with number 1 wins.
  assert.equal(a.tag, '04aabbccddee01');
  assert.deepEqual(a.colors, ['#FF0000']);
  assert.equal(a.gross_g, 880);
  assert.equal(a.empty_g, 200);
  assert.equal(a.location, 'Desk');
  assert.equal(a.created, 1700000000);

  // Empty weight from "new" minus label weight; note without control characters.
  assert.equal(b1.empty_g, 200);
  assert.equal(b1.gross_g, 600);
  assert.equal(b1.note, 'line1 / line2 \\ x');
  assert.equal(b1.location, 'Shelf X');
  assert.equal(b2.tag, '');
  assert.equal(b2.source_id, '2');

  assert.equal(d.gross_g, -1);
  assert.equal(d.empty_g, -1);
  assert.equal(d.label_g, 1000);
});

test('consumption since the weighing is deducted', () => {
  const db = row({ 0: '7', 2: 'PLA', 9: '150', 11: '500', 17: f32(35.6) });
  const r = convert({ db, labels });
  assert.equal(r.spools[0].gross_g, 464);
});

test('existing spools are skipped', () => {
  const db = [
    row({ 0: '1', 1: '04AABBCCDDEE01', 2: 'PLA', 13: '1700000000' }),
    row({ 0: '2', 2: 'PETG', 7: 'B', 13: '1700000100' }),
    row({ 0: '3', 2: 'PETG', 7: 'B', 13: '1700000100' }),
  ].join('\n');
  const existing = [
    { tag: '04aabbccddee01', material: 'PLA', brand: '', color_name: '', subtype: '', created: 1700000000 },
    { tag: '', material: 'PETG', brand: 'B', color_name: '', subtype: '', created: 1700000100 },
  ];
  const r = convert({ db, existing, labels });
  assert.deepEqual(r.skipped, [{ id: '1', reason: 'already_there' }, { id: '2', reason: 'already_there' }]);
  assert.equal(r.spools.length, 1);
  assert.equal(r.spools[0].source_id, '3');
});

test('long fields are shortened and reported', () => {
  const db = row({ 0: '1', 2: 'PLA', 7: 'B'.repeat(40) });
  const r = convert({ db, labels });
  assert.equal(r.spools[0].brand.length, 31);
  assert.deepEqual(r.clipped, [{ id: '1', field: 'brand' }]);
});

test('several tags, opacity, TD value and consumption', () => {
  const f = new Array(25).fill('');
  Object.assign(f, { 0: '1', 1: '04AA01;04AA02;04AA02;x', 2: 'PETG', 5: 'FF000080;00FF00FF', 16: f32(123.44), 23: '2', 24: '3.5' });
  const r = convert({ db: f.join(','), labels });
  const [a, b] = r.spools;
  assert.equal(a.tag, '04aa01');
  assert.deepEqual(a.tags, ['04aa02']);
  assert.deepEqual(a.alpha, [128, 255]);
  assert.equal(a.td, 3.5);
  assert.equal(a.printed_g, 123.4);
  assert.equal(b.tag, '');
  assert.equal(b.tags, undefined);
  assert.equal(b.printed_g, undefined);
  // One known additional tag is enough to recognize the spool.
  const again = convert({ db: f.join(','), labels, existing: [{ tag: '04ff', tags: ['04aa02'], material: 'PETG', created: 1 }] });
  assert.equal(again.skipped[0].reason, 'already_there');
});

test('several identical spools become stock', () => {
  const many = (o) => convert({ db: row({ 0: '1', 2: 'PLA', 8: '1000', 13: '1700000000', ...o }), labels });
  let r = many({ 23: '4' });
  assert.deepEqual(r.spools.map((s) => [s.count, s.tag]), [[4, '']]);
  r = many({ 1: '04AA01', 11: '900', 23: '4' });   // one opened, three in stock
  assert.deepEqual(r.spools.map((s) => [s.count, s.tag, s.gross_g]), [[undefined, '04aa01', 900], [3, '', -1]]);
  // Two of them already there: only the missing ones are added
  const have = { material: 'PLA', brand: '', color_name: '', subtype: '', created: 1700000000, tag: '' };
  r = convert({ db: row({ 0: '1', 2: 'PLA', 13: '1700000000', 23: '4' }), labels, existing: [{ ...have, count: 2 }] });
  assert.equal(r.spools[0].count, 2);
  r = convert({ db: row({ 0: '1', 2: 'PLA', 13: '1700000000', 23: '4' }), labels, existing: [{ ...have, count: 4 }] });
  assert.equal(r.spools.length, 0);
  assert.equal(r.skipped.length, 1);
});

test('wrong version is detected', () => {
  assert.equal(convert({ db: '', dbm: '{"version":"2.0.0"}', labels }).version_ok, false);
});

test('JSON Lines without helper fields', () => {
  const r = convert({ db: row({ 0: '1', 2: 'PLA' }), labels });
  const lines = toJsonl(r.spools).trim().split('\n').map((l) => JSON.parse(l));
  assert.equal(lines[0].format, 'spulwart-inventory');
  assert.equal(lines[1].material, 'PLA');
  assert.equal('source_id' in lines[1], false);
});
