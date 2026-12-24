// Empty weight of an opened spool from three diameters.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { estimate, lighterOne } from '../src/lib/ruler.js';

// Weight of a made-up spool: 1 kg fills the ring from the core to 5 mm below the rim.
const spool = (rest, { rim = 200, core = 80, empty = 240, label = 1000 } = {}) => {
  const full = rim - 10;
  return { rim, core, label, gross: rest + empty, winding: Math.sqrt(core ** 2 + (rest / label) * (full ** 2 - core ** 2)).toFixed(1) };
};

test('exact readings give back the empty weight', () => {
  for (const rest of [60, 100, 350, 500, 900]) {
    const r = estimate(spool(rest));
    assert.ok(Math.abs(r.empty - 240) <= 5 && Math.abs(r.rest - rest) <= 5, `${rest} g: ${JSON.stringify(r)}`);
  }
  assert.ok(Math.abs(estimate(spool(120, { rim: 160, core: 90, empty: 130, label: 500 })).empty - 130) <= 5);
});

test('the emptier the spool, the smaller the error; a reading that is 2 mm off stays within it', () => {
  const off = [80, 300, 600].map((g) => estimate(spool(g)).off);
  assert.ok(off[0] < off[1] && off[1] < off[2] && off[0] <= 25, off.join(' '));
  for (const rest of [80, 300, 600]) {
    const s = spool(rest);
    for (const d of [-2, 2]) {
      const r = estimate({ ...s, winding: Number(s.winding) + d });
      assert.ok(Math.abs(r.empty - 240) <= r.off + 5, `${rest} g, ${d} mm: ${JSON.stringify(r)}`);
    }
  }
});

test('input that does not fit', () => {
  const s = spool(300);
  assert.equal(estimate({ ...s, core: '' }).error, 'missing');
  assert.equal(estimate({ ...s, gross: '' }).error, 'missing');
  assert.equal(estimate({ ...s, winding: 70 }).error, 'order');
  assert.equal(estimate({ ...s, winding: 210 }).error, 'order');
  assert.equal(estimate({ ...s, core: 195, winding: 198 }).error, 'order');
  assert.equal(estimate({ ...s, gross: 1500 }).error, 'weight');
  assert.equal(estimate({ ...s, winding: String(s.winding).replace('.', ',') }).error, undefined);
  assert.equal(estimate({ ...spool(1000), winding: 198 }).rest, 1000, 'nearly up to the rim: full');
});

test('a lighter spool of the same brand gives a better estimate', () => {
  const s = (id, gross_g, more = {}) => ({ id, brand: 'Muster', label_g: 1000, gross_g, empty_g: -1, ...more });
  const list = [s(1, 800), s(2, 420), s(3, 300, { archived: true }), s(4, 310, { empty_g: 240 }), s(5, 260, { brand: 'Andere' }), s(6, 350, { label_g: 750 })];
  assert.equal(lighterOne(list, { id: 1, brand: 'MUSTER ', label: '1000', gross: '800' }).id, 2);
  assert.equal(lighterOne(list, { id: 2, brand: 'Muster', label: 1000, gross: 420 }), null);
  assert.equal(lighterOne(list, { id: 0, brand: '', label: 1000, gross: 900 }), null);
});
