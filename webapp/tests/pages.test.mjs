import test from 'node:test';
import assert from 'node:assert/strict';
import { pageOf } from '../src/lib/pages.js';

const list = Array.from({ length: 45 }, (_, i) => i + 1);

test('pages of a list', () => {
  assert.deepEqual({ ...pageOf(list, 1, 20), rows: undefined }, { rows: undefined, page: 1, pages: 3, first: 1, last: 20 });
  assert.deepEqual(pageOf(list, 3, 20).rows, [41, 42, 43, 44, 45]);
  assert.equal(pageOf(list, 3, 20).last, 45);
  assert.equal(pageOf(list, 9, 20).page, 3);   // fewer than before: the last page
  assert.equal(pageOf(list, 0, 20).page, 1);
  assert.equal(pageOf(list.slice(0, 40), 2, 20).pages, 2);
  assert.deepEqual(pageOf([], 2, 20), { rows: [], page: 1, pages: 1, first: 0, last: 0 });
  assert.equal(pageOf(list, 2, 0).rows.length, 45);
});
