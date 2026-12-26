// The spools of the device, read once in parts and afterwards only what has changed (tests/spoollist.test.mjs).
// Search, filters and sorting need all of them, but a weighing must not send hundreds again.
export const PART = 100;   // spools per request: in between, the device answers others

// get(query) answers like api('/api/spools' + query). Returns a function that brings the list up to date and
// answers like the device: { ok, status, data: { spools, generation } }; the array is a new one every time.
export function spoolList(get) {
  let have = null;              // { spools, generation }
  let turn = Promise.resolve(); // one after the other: whoever asks after a change must not get an answer from before

  // An answer that is a page: read the rest. Something changed in between: the positions no longer fit, start again.
  async function rest(first) {
    const { generation, total = 0 } = first;
    let spools = first.spools;
    while (spools.length < total) {
      const r = await get(`?offset=${spools.length}&limit=${PART}`);
      if (!r.ok) return r;
      if (r.data.generation !== generation) return null;
      if (!r.data.spools.length) break;
      spools = [...spools, ...r.data.spools];
    }
    have = { spools, generation };
    return { ok: true };
  }

  async function update() {
    for (let tries = 0; tries < 4; tries++) {
      const r = await get(`?limit=${PART}${have ? `&since=${have.generation}` : ''}`);
      if (!r.ok) return r;
      const d = r.data;
      if (have && d.since === have.generation) {
        const changed = new Map(d.spools.map((s) => [s.id, s]));
        const gone = new Set(d.removed);
        const spools = have.spools.filter((s) => !gone.has(s.id)).map((s) => changed.get(s.id) ?? s);
        const known = new Set(spools.map((s) => s.id));
        have = { spools: [...spools, ...d.spools.filter((s) => !known.has(s.id))], generation: d.generation };
        if (d.total === undefined || d.total === have.spools.length) return { ok: true };
        have = null;   // must not happen: read everything again
        continue;
      }
      const done = await rest(d);
      if (done) return done;
      have = null;
    }
    // It changes all the time: everything in one go.
    const r = await get('');
    if (r.ok) have = { spools: r.data.spools, generation: r.data.generation };
    return r;
  }

  return () => {
    const mine = turn.then(async () => {
      const r = await update();
      return r.ok ? { ok: true, status: 200, data: { spools: [...have.spools], generation: have.generation } } : r;
    });
    turn = mine.catch(() => {});
    return mine;
  };
}
