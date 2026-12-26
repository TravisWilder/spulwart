// Labels: settings, layout and pages. Made-up data only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { FIELDS, ROLLS, SHEETS, automation, hookUrl, labelSize, layout, newHookId, pages, spoolUrl, validLabel } from '../src/lib/labels.js';

const spool = { id: 17, material: 'PETG', subtype: 'Basic', brand: 'Musterfilament', color_name: 'Mitternachtsblau', nozzle_min_c: 230, nozzle_max_c: 250,
  label_g: 1000, location: 'Regal A', place: 3, note: 'nur für Halter' };

test('settings: anything unknown falls back', () => {
  const d = validLabel();
  assert.deepEqual([d.kind, d.w, d.h, d.sheet], ['roll', 50, 30, 'a24']);
  assert.deepEqual(validLabel({ kind: 'x', w: 5, h: '1e9', sheet: 'constructor', fields: ['bad'] }), d);
  assert.deepEqual(validLabel({ kind: 'sheet', w: '62', h: 29.04, sheet: 'a21', fields: ['note', 'qr', 'x'] }), { kind: 'sheet', w: 62, h: 29, sheet: 'a21', fields: ['qr', 'note'] });
  assert.deepEqual(labelSize({ ...d, kind: 'sheet' }), [70, 37]);
});

test('address like on the NFC tag', () => {
  assert.equal(spoolUrl('spulwart', 17), 'http://spulwart.local/#spool=17');
  assert.equal(spoolUrl('spulwart.example', 17), 'http://spulwart.example/#spool=17');
});

test('everything stays inside the label', () => {
  for (const [w, h] of [...ROLLS, [15, 10], [25, 67], [100, 62]]) {
    for (const fields of [FIELDS, ['qr'], ['qr', 'number'], ['number', 'material']]) {
      const l = layout(spool, { kind: 'roll', w, h, fields });
      const text = l.lines.reduce((a, x) => a + x.size * 1.15, 0), gap = l.code && l.lines.length ? l.pad : 0;
      const where = `${w}x${h} ${fields}`;
      assert.ok((l.tall ? l.code + gap + text : Math.max(l.code, text)) <= h - 2 * l.pad + 0.1, where);
      assert.ok(l.code <= w - 2 * l.pad && l.lines.every((x) => x.size >= 1 && x.text), where);
      if (fields.includes('qr') && w >= 30) assert.ok(l.code >= 12, `code too small: ${where}`);
    }
  }
});

test('lines: empty fields are left out, the last ones go first', () => {
  const o = { kind: 'roll', w: 50, h: 30, fields: FIELDS };
  assert.deepEqual(layout({ id: 3, material: 'PLA' }, o).lines.map((x) => x.text), ['#3', 'PLA']);
  assert.deepEqual(layout(spool, { ...o, w: 100, h: 62 }).lines.map((x) => x.text),
    ['#17', 'PETG Basic', 'Musterfilament', 'Mitternachtsblau', '230–250 °C', '1000 g', 'Regal A · 3', 'nur für Halter']);
  const small = layout(spool, { ...o, w: 40, h: 12 }).lines.map((x) => x.field);
  assert.ok(small.length < 8 && small[0] === 'number' && small[1] === 'material');
});

test('pages: one label each, or a sheet that may already be used in part', () => {
  const list = Array.from({ length: 25 }, (_, i) => ({ id: i + 1 }));
  assert.equal(pages(list, validLabel()).length, 25);
  const o = validLabel({ kind: 'sheet', sheet: 'a24' });
  const p = pages(list, o);
  assert.deepEqual(p.map((x) => x.labels.length), [24, 1]);
  assert.deepEqual([p[0].labels[4].x, p[0].labels[4].y], [70, 37.5]);
  const q = pages(list, o, 23);
  assert.deepEqual(q.map((x) => x.labels.length), [1, 24]);
  assert.deepEqual([q[0].labels[0].x, q[0].labels[0].y, q[1].labels[0].spool.id], [140, 259.5, 2]);
  assert.deepEqual(pages(list, o, 999).map((x) => x.labels.length), [1, 24]);
  for (const g of Object.values(SHEETS)) {   // fits on A4
    assert.ok(g.left + g.cols * g.w + (g.cols - 1) * g.gx <= 210 && g.top + g.rows * g.h + (g.rows - 1) * g.gy <= 297);
  }
});

test('Home Assistant: the ID is added to an address without one', () => {
  const id = newHookId();
  assert.match(id, /^spulwart-[0-9a-f]{32}$/);
  assert.notEqual(id, newHookId());
  const tail = `/api/webhook/${id}`;
  for (const [typed, want] of [['192.0.2.7:8123', '192.0.2.7:8123'], [' ha.test:8123/ ', 'ha.test:8123'], ['ha.test', 'ha.test:8123'], ['https://192.0.2.7:8123/', 'https://192.0.2.7:8123'],
    ['HTTP://ha.test:8123/lovelace/0', 'http://ha.test:8123'], ['https://ha.test', 'https://ha.test']]) assert.equal(hookUrl(typed, id), want + tail);
  assert.equal(hookUrl('http://ha.test:8123/api/webhook/own', id), 'http://ha.test:8123/api/webhook/own');
  assert.equal(hookUrl('  ', id), '');
  assert.ok(automation(id, 'N', 'P').includes(`webhook_id: "${id}"`) && automation(id, 'N', 'P').includes('data: "{{ trigger.json.data }}"'));
  assert.equal(validLabel({ kind: 'ha' }).kind, 'ha');
});
