import test from 'node:test';
import assert from 'node:assert/strict';
import { spoolList, PART } from '../src/lib/spoollist.js';

// A device like web_inventory.cpp: pages, changes since a generation.
function device(n) {
  const d = { generation: 500, log: [], spools: Array.from({ length: n }, (_, i) => ({ id: i + 1, g: 0 })), asked: [], hook: null, known: true };
  d.set = (id, g) => { const s = d.spools.findIndex((x) => x.id === id); if (s < 0) d.spools.push({ id, g }); else d.spools[s] = { id, g }; d.log.push([++d.generation, id]); };
  d.drop = (id) => { d.spools = d.spools.filter((s) => s.id !== id); d.log.push([++d.generation, id]); };
  d.get = async (query) => {
    d.asked.push(query);
    if (d.fail) return { ok: false, status: 0, data: { error: 'network' } };
    const q = new URLSearchParams(query);
    const base = { generation: d.generation, total: d.spools.length };
    let r;
    if (q.has('since') && d.known) {
      const ids = [...new Set(d.log.filter(([g]) => g > q.get('since')).map(([, id]) => id))];
      r = { ...base, since: Number(q.get('since')), removed: ids.filter((id) => !d.spools.some((s) => s.id === id)), spools: d.spools.filter((s) => ids.includes(s.id)) };
    } else {
      const from = Number(q.get('offset') ?? 0);
      r = { ...base, spools: d.spools.slice(from, from + Number(q.get('limit') ?? 1e9)) };
    }
    d.hook?.();
    return { ok: true, status: 200, data: structuredClone(r) };
  };
  return d;
}

test('reads in parts, then only what has changed', async () => {
  const d = device(PART * 2 + 30);
  const list = spoolList(d.get);
  let r = await list();
  assert.deepEqual(r.data, { spools: d.spools, generation: 500 });
  assert.equal(d.asked.length, 3);
  d.set(7, 99);
  d.drop(8);
  d.set(1000, 5);
  d.asked = [];
  r = await list();
  assert.deepEqual(r.data, { spools: d.spools, generation: 503 });
  assert.deepEqual(d.asked, [`?limit=${PART}&since=500`]);
  // Nothing new: nothing but the counter. What a view does to its array does not get back in here.
  r.data.spools.pop();
  assert.equal((await list()).data.spools.length, d.spools.length);
  // A new spool that is gone again, all of it unseen.
  d.set(1001, 1);
  d.drop(1001);
  assert.deepEqual((await list()).data.spools, d.spools);
});

test('after a restart of the device everything is read again', async () => {
  const d = device(5);
  const list = spoolList(d.get);
  await list();
  d.generation = 20;
  d.known = false;
  d.spools = [{ id: 3, g: 1 }];
  assert.deepEqual((await list()).data, { spools: [{ id: 3, g: 1 }], generation: 20 });
});

test('a change between two parts: no spool missing or twice', async () => {
  const d = device(PART + 50);
  const list = spoolList(d.get);
  let once = true;
  d.hook = () => { if (once) d.drop(1); once = false; };
  assert.deepEqual((await list()).data, { spools: d.spools, generation: d.generation });
  // Changes with every answer: in the end in one go.
  const e = device(PART + 50);
  e.hook = () => e.set(2, e.generation);
  const r = await spoolList(e.get)();
  assert.equal(r.data.spools.length, PART + 50);
  assert.equal(e.asked.at(-1), '');
});

test('errors keep the list, requests go one after the other', async () => {
  const d = device(3);
  const list = spoolList(d.get);
  await list();
  d.fail = true;
  assert.equal((await list()).ok, false);
  d.fail = false;
  const early = list();
  d.set(2, 42);
  const late = list();
  await early;
  assert.equal((await late).data.spools[1].g, 42);
  assert.deepEqual((await spoolList(device(0).get)()).data.spools, []);
});
