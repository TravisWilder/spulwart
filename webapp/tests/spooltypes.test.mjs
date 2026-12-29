// Tests for the spool types. Made-up data only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { validTypes, withType, withoutType, typesFromSpools, MAX_TYPES } from '../src/lib/spooltypes.js';

test('check stored data', () => {
  assert.deepEqual(validTypes({}), []);
  assert.deepEqual(validTypes({ types: [{ name: ' Pappe ', g: '147,4' }, { name: 'Kunststoff', g: 190 }, { name: 'pappe', g: 150 }, { name: '', g: 5 }, { name: 'leer', g: '' }, null, { name: 7, g: 7 }] }),
    [{ name: 'Kunststoff', g: 190 }, { name: 'pappe', g: 150 }]);
  assert.equal(validTypes({ types: [{ name: 'x'.repeat(60), g: 100 }] })[0].name.length, 40);
  assert.equal(validTypes({ types: Array.from({ length: 80 }, (_, i) => ({ name: `Art ${i}`, g: 100 })) }).length, MAX_TYPES);
});

test('add, replace, remove', () => {
  const a = withType([], { name: 'Pappe', g: 147 });
  assert.deepEqual(withType(a, { name: 'PAPPE', g: 150 }), [{ name: 'PAPPE', g: 150 }]);
  assert.deepEqual(withoutType(a, 'Pappe'), []);
});

test('picture of a type', () => {
  const a = withType([], { name: 'Pappe', g: 147, img: 'karton-1' });
  assert.deepEqual(a, [{ name: 'Pappe', g: 147, img: 'karton-1' }]);
  assert.deepEqual(withType(a, { name: 'pappe ', g: 150 }), [{ name: 'pappe', g: 150, img: 'karton-1' }]);   // saved from the spool dialog
  assert.deepEqual(withType(a, { name: 'Pappe', g: 147, img: '' }), [{ name: 'Pappe', g: 147 }]);
  assert.deepEqual(withType(a, { name: 'Pappe', g: 147, img: 'neu' })[0].img, 'neu');
  assert.deepEqual(validTypes({ types: [{ name: 'Pappe', g: 147, img: '../x' }] }), [{ name: 'Pappe', g: 147 }]);
});

test('from own spools', () => {
  const s = (brand, label_g, empty_g, gross_g = -1) => ({ brand, label_g, empty_g, gross_g });
  const rows = typesFromSpools([s('B', 1000, 200), s('A', 1000, 163), s('a ', 1000, 163, 163), s('A', 250, 64), s('A', 1000, -1), s('', 1000, 180)], 'a');
  assert.deepEqual(rows, [{ brand: 'A', label: 250, g: 64, n: 1, measured: false, estimated: false }, { brand: 'A', label: 1000, g: 163, n: 2, measured: true, estimated: false },
    { brand: 'B', label: 1000, g: 200, n: 1, measured: false, estimated: false }]);
});
