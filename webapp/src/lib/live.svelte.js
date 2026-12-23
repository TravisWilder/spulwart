// Status of the device for the header, on every page (rules: live.js).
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

// Input in forms that are still on the page: in that case the page does not reload by itself.
const touched = new Set();
document.addEventListener('input', (e) => { if (e.target.closest?.('form')) touched.add(e.target); }, true);
export function unsaved() {
  for (const el of touched) if (!el.isConnected) touched.delete(el);
  return touched.size > 0 || document.querySelector('dialog[open]') !== null;
}
