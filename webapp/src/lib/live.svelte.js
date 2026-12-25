// Status of the device for the header, on every page (rules: live.js).
import { untrack } from 'svelte';
import { api, poll } from './api.svelte.js';
import { next, running, start } from './live.js';

export const live = $state({ st: start() });

// Polls every four seconds, during an update every second. Returns a function to stop it.
export function watchLive() {
  return poll(async () => {
    const r = await api('/api/live', undefined, { timeout: 4000 });
    live.st = next(live.st, r, Date.now());
  }, () => (running(live.st) ? 1000 : 4000));
}

// Runs `load` now and again whenever the inventory has changed elsewhere: at the display, by weighing, in
// another browser. `load` returns the counter that came with its data (generation in /api/spools), undefined if
// it failed; the next answer of /api/live then tries again. Call it while a component is being set up; returns a
// function that loads right away.
export function followInventory(load) {
  let seen;
  let busy = null;
  const run = () => (busy ??= load().then((g) => { seen = g ?? seen; }).finally(() => { busy = null; }));
  $effect(() => {
    const now = live.st.inventory;   // every answer sets live.st, so this runs every time, not only on a change
    untrack(() => { if (seen === undefined || (now !== null && now !== seen)) run(); });
  });
  // After a change of its own, a request that is already on the way may still bring the old state.
  return async () => { if (busy) await busy; return run(); };
}

// Input in forms that are still on the page: in that case the page does not reload by itself.
const touched = new Set();
document.addEventListener('input', (e) => { if (e.target.closest?.('form')) touched.add(e.target); }, true);
export function unsaved() {
  for (const el of touched) if (!el.isConnected) touched.delete(el);
  return touched.size > 0 || document.querySelector('dialog[open]') !== null;
}
