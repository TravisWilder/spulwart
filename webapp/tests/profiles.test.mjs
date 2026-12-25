import assert from 'node:assert/strict';
import { test } from 'node:test';
import { deflateRawSync } from 'node:zlib';
import { genericFor, genericName, kChoices, kToSpool, mergeProfiles, readPreset, readProfileFile } from '../src/lib/profiles.js';

const preset = (id, name, type = 'PETG') => ({ filament_id: id, name, filament_type: [type], from: 'User' });
const bytes = (s) => new TextEncoder().encode(s);

// Small ZIP built by hand: entries, central directory, end record.
function zip(files) {
  const parts = [], dir = [];
  let at = 0;
  for (const [name, text, method] of files) {
    const n = bytes(name), raw = bytes(text), data = method === 8 ? new Uint8Array(deflateRawSync(raw)) : raw;
    const h = new DataView(new ArrayBuffer(30));
    h.setUint32(0, 0x04034b50, true); h.setUint16(8, method, true);
    h.setUint32(18, data.length, true); h.setUint32(22, raw.length, true); h.setUint16(26, n.length, true);
    const c = new DataView(new ArrayBuffer(46));
    c.setUint32(0, 0x02014b50, true); c.setUint16(10, method, true);
    c.setUint32(20, data.length, true); c.setUint32(24, raw.length, true); c.setUint16(28, n.length, true); c.setUint32(42, at, true);
    parts.push(new Uint8Array(h.buffer), n, data);
    dir.push(new Uint8Array(c.buffer), n);
    at += 30 + n.length + data.length;
  }
  const size = dir.reduce((a, b) => a + b.length, 0);
  const e = new DataView(new ArrayBuffer(22));
  e.setUint32(0, 0x06054b50, true); e.setUint16(8, files.length, true); e.setUint16(10, files.length, true);
  e.setUint32(12, size, true); e.setUint32(16, at, true);
  return new Blob([...parts, ...dir, new Uint8Array(e.buffer)]).arrayBuffer();
}

test('profile from Bambu Studio: ID, name without printer, type', () => {
  assert.deepEqual(readPreset(preset('P1234567', 'Beispiel PETG @Bambu Lab H2C')), { id: 'P1234567', name: 'Beispiel PETG', type: 'PETG' });
  assert.equal(readPreset({ name: 'ohne Kennung' }), null);
  assert.equal(readPreset(preset('../x', 'böse')), null);
  assert.equal(readPreset([]), null);
});

test('files: single JSON and export as ZIP', async () => {
  const one = await readProfileFile('a.json', bytes(JSON.stringify(preset('P1', 'x'))).buffer);
  assert.deepEqual(one, { found: [], skipped: 1 });   // identifier too short
  const buf = await zip([
    ['bundle_structure.json', '{}', 0],
    ['f/a.json', JSON.stringify(preset('P1234567', 'Beispiel A @H2C')), 8],
    ['f/a2.json', JSON.stringify(preset('P1234567', 'Beispiel A @X1C')), 0],
    ['f/b.json', JSON.stringify({ name: 'nur Ableitung' }), 8],
  ]);
  const r = await readProfileFile('x.bbsflmt', buf);
  assert.deepEqual(r.found, [{ id: 'P1234567', name: 'Beispiel A', type: 'PETG' }]);
  assert.equal(r.skipped, 1);
  assert.deepEqual(await readProfileFile('x.txt', bytes('kein json').buffer), { found: [], skipped: 1 });
});

test('merging: new name applies, type stays', () => {
  const m = mergeProfiles([{ id: 'A11', name: 'alt', type: 'ABS' }], [{ id: 'A11', name: 'neu', type: '' }, { id: 'B11', name: 'b', type: 'PLA' }]);
  assert.deepEqual(m, [{ id: 'B11', name: 'b', type: 'PLA' }, { id: 'A11', name: 'neu', type: 'ABS' }]);
});

test('generic profile as on the device', () => {
  const g = [{ id: 'GFL99', type: 'PLA' }, { id: 'GFL98', type: 'PLA-CF' }, { id: 'GFG99', type: 'PETG' }];
  assert.equal(genericFor(g, 'PLA+')?.id, 'GFL99');
  assert.equal(genericFor(g, 'pla', 'CF')?.id, 'GFL98');
  assert.equal(genericFor(g, 'PLA-GF'), null);
  assert.equal(genericFor(g, ''), null);
  assert.deepEqual(g.map(genericName), ['Generic PLA', 'Generic PLA-CF', 'Generic PETG']);   // as in the slicer, in every language
});

test('K values: one choice per nozzle, find the saved choice again', () => {
  const rows = [
    { idx: 5, extruder: 1, flow: 'S', diameter: '0.4', filament: 'GFB99', name: 'ABS eins', k: 0.026 },
    { idx: 6, extruder: 1, flow: 'S', diameter: '0.4', filament: 'GFB99', name: 'ABS zwei', k: 0.023 },
    { idx: 0, extruder: 0, flow: 'S', diameter: '0.4', filament: 'GFB99', name: 'ABS eins', k: 0.026 },
    { idx: 4, extruder: 1, flow: 'S', diameter: '0.4', filament: 'GFG99', name: 'PETG', k: 0.02 },
  ];
  const saved = [{ extruder: 1, flow: 'S', diameter: '0.4', k: 0.0231, name: 'ABS zwei' }, { extruder: 0, flow: 'H', diameter: '0.6', k: 0.03, name: 'weg' }];
  const g = kChoices(rows, 'GFB99', saved);
  assert.deepEqual(g.map((x) => [x.key, x.options.length, x.value]), [['0|S|0.4', 1, ''], ['0|H|0.6', 1, 'saved'], ['1|S|0.4', 2, '6']]);
  assert.ok(g[1].options[0].missing);
  g[0].value = '0';
  assert.deepEqual(kToSpool(g).map((k) => [k.extruder, k.k, k.name]), [[0, 0.026, 'ABS eins'], [0, 0.03, 'weg'], [1, 0.023, 'ABS zwei']]);
  assert.deepEqual(kToSpool(kChoices(rows, 'GFG99')), []);
  // Second printer: its own group after that of the first, the number is stored in the spool.
  const two = [...rows, { ...rows[0], printer: 1, k: 0.03, name: 'zweiter' }].filter((r) => r.filament === 'GFB99');
  const g2 = kChoices(two, 'GFB99', [{ printer: 1, extruder: rows[0].extruder, flow: rows[0].flow, diameter: rows[0].diameter, k: 0.03, name: 'zweiter' }]);
  assert.equal(g2.at(-1).printer, 1);
  assert.equal(g2.slice(0, -1).every((x) => x.value === ''), true);
  assert.deepEqual(kToSpool(g2).map((k) => [k.printer, k.name]), [[1, 'zweiter']]);
});
