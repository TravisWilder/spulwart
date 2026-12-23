// Tests for the color list. Made-up data only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { PALETTE, paletteColors, isPaletteName, parseHex, ownColors } from '../src/lib/colors.js';

test('read a color code', () => {
  assert.equal(parseHex('1565C0'), '#1565c0');
  assert.equal(parseHex(' #1565c0 '), '#1565c0');
  assert.equal(parseHex('#16c'), '#1166cc');
  for (const x of ['', '#12', 'rot', '#12345g', '#1234567', null]) assert.equal(parseHex(x), null);
});

test('basic colors: valid, no duplicates, names fit the field', () => {
  assert.equal(new Set(PALETTE.map((p) => p[0])).size, PALETTE.length);
  assert.equal(new Set(PALETTE.map((p) => p[1])).size, PALETTE.length);
  for (const [hex, de, en] of PALETTE) assert.ok(parseHex(hex) === hex && de.length <= 31 && en.length <= 31, hex);
  assert.deepEqual(paletteColors('de')[0], { colors: ['#ffffff'], name: 'Weiß' });
  assert.equal(paletteColors('en')[0].name, 'White');
  assert.ok(isPaletteName('Blau') && isPaletteName('Blue') && !isPaletteName('Mitternacht'));
});

test('colors of own spools: no duplicates, best matches first', () => {
  const s = (id, brand, material, name, ...colors) => ({ id, brand, material, color_name: name, colors });
  const list = [s(1, 'B', 'ABS', 'Grau', '#777777'), s(2, 'A', 'ABS', 'Rot', '#ff0000'), s(3, 'B', 'PLA', 'Blau', '#0000ff'),
    s(4, 'a', 'pla', 'Gelb', '#ffff00'), s(5, 'B', 'PLA', 'Rot', '#ff0000'), s(6, 'A', 'PLA', 'Regenbogen', '#ff0000', '#00ff00'), { id: 7, colors: [] }];
  assert.deepEqual(ownColors(list, { brand: 'A', material: 'PLA' }).map((x) => x.name), ['Gelb', 'Regenbogen', 'Rot', 'Blau', 'Grau']);
  assert.deepEqual(ownColors(list, { brand: 'A', material: 'PLA', exceptId: 4 })[0].colors, ['#ff0000', '#00ff00']);
  assert.equal(ownColors([], {}).length, 0);
});
