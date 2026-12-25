// Header: derive from the responses of /api/live whether the device is reachable, how the
// printer is doing and how far an update has got. Plain JavaScript (tests/live.test.mjs).

export const start = () => ({
  reach: 'unknown',   // unknown, ok, lost
  misses: 0,
  page: '',           // version this page was loaded with
  version: '',        // version currently running
  uptime: 0,
  printers: [],
  inventory: null,    // change counter of the inventory (followInventory in live.svelte.js)
  update: null,       // { phase, percent, version, error }; plus the phases done and unchanged
  found: '',          // newer version the device has found at its update source
  since: 0,           // start of the restart (ms)
  safe: false,        // safe mode after several crashes
});

const ACTIVE = ['preparing', 'writing', 'verifying', 'restarting'];
export const running = (st) => ACTIVE.includes(st.update?.phase);

const RESTART_MS = 120000;   // no restart takes longer, not even with a rollback to the old version

// Next state. r is the response of api(): { ok, status, data }.
export function next(st, r, now) {
  if (!r.ok && r.status > 0) return { ...st, reach: 'ok', misses: 0 };   // it responds, just not with this
  if (!r.ok) return missed({ ...st, misses: st.misses + 1 }, now);
  const d = r.data;
  const out = { ...st, reach: 'ok', misses: 0, page: st.page || d.version, version: d.version, uptime: d.uptime_s, printers: d.printers ?? [], inventory: d.inventory ?? null, found: d.new_version ?? '', safe: !!d.safe };
  if (d.update) {
    out.update = d.update;
    if (d.update.phase === 'restarting' && st.update?.phase !== 'restarting') out.since = now;
  } else if (running(st)) {
    // Restarted? Then the new version is running, or the device has rolled back to the old one.
    const restarted = d.uptime_s < st.uptime;
    out.update = !restarted ? null : { phase: d.version === st.update.version ? 'done' : 'unchanged', version: d.version };
  } else if (st.update?.phase === 'failed') {
    out.update = null;   // the device shows the error only for a while
  }
  return out;
}

// A single lost response does not count. During the restart after an update, silence is normal.
function missed(st, now) {
  if (st.misses < 2) return st;
  const u = st.update;
  if (running(st) && (u.phase === 'verifying' || u.phase === 'restarting' || u.percent >= 95)) {
    const since = u.phase === 'restarting' ? st.since : now;
    if (now - since < RESTART_MS) return { ...st, since, update: { ...u, phase: 'restarting' } };
  }
  return { ...st, reach: 'lost' };
}

// The UI belongs to a different version than the device: reload.
export const outdated = (st) => st.update?.phase === 'done' || (st.page !== '' && st.version !== st.page);

// Color of the dot: update, lost, unknown, ok (a printer is connected), off (none).
export function dot(st) {
  if (st.reach !== 'ok') return st.reach;   // still 'ok' during the restart after an update
  if (running(st)) return 'update';
  return st.printers.some((p) => p.link === 'online') ? 'ok' : 'off';
}
