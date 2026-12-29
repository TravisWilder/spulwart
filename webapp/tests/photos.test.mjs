// Tests for the pictures of empty spools. Made-up addresses; the list is the real one of this repository.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { photoBase, photoId, photoUrl, validPhotos } from '../src/lib/photos.js';

const source = 'https://github.com/someone/spulwart/releases/latest/download/update.json';
const base = 'https://raw.githubusercontent.com/someone/spulwart/HEAD/docs/img/spools/';

test('address of a picture', () => {
  assert.equal(photoBase(source), base);
  assert.equal(photoUrl(source, 'sunlu-blue'), `${base}sunlu-blue.jpg`);
  for (const s of ['https://example.test/someone/spulwart/releases/latest/download/update.json', 'https://github.com/update.json', '', undefined]) assert.equal(photoUrl(s, 'sunlu-blue'), '');
  for (const id of ['../x', 'a/b', 'A', 'a.jpg', '-a', 'x'.repeat(41), '', null, 7]) { assert.equal(photoId(id), ''); assert.equal(photoUrl(source, id), ''); }
});

test('check the loaded list', () => {
  const ok = { id: 'a', g: 200, de: ' Eins ', en: 'One' };
  assert.deepEqual(validPhotos({ spools: [ok, { ...ok, id: '../b' }, { ...ok, id: 'c', g: '200' }, { ...ok, id: 'd', de: 7 }, null] }, 'de'), [{ id: 'a', g: 200, name: 'Eins' }]);
  assert.equal(validPhotos({ spools: [ok] }, 'en')[0].name, 'One');
  for (const d of [null, {}, { spools: 'x' }, []]) assert.deepEqual(validPhotos(d, 'de'), []);
});

test('the list of this repository', () => {
  const d = JSON.parse(readFileSync(new URL('../../docs/img/spools/spools.json', import.meta.url), 'utf8'));
  for (const lang of ['de', 'en']) {
    const list = validPhotos(d, lang);
    assert.equal(list.length, d.spools.length);
    assert.equal(new Set(list.map((x) => x.name)).size, list.length);
    for (const [i, x] of list.entries()) assert.equal(x.name, d.spools[i][lang]);   // nothing cut off
    for (const x of list) assert.ok(readFileSync(new URL(`../../docs/img/spools/${x.id}.jpg`, import.meta.url)).length > 1000);
  }
});
