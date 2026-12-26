// Spool types on the device (/api/store?name=spooltypes), the same for all browsers.
import { api } from './api.svelte.js';
import { validTypes } from './spooltypes.js';
import { sending } from './unsaved.js';

export const spoolTypes = $state({ loaded: false, list: [] });

export async function loadTypes() {
  const r = await api('/api/store?name=spooltypes');
  if (r.ok) Object.assign(spoolTypes, { loaded: true, list: validTypes(r.data) });
  return r;
}

// change(list) returns the new list, computed from the device's current state: that way
// a second browser loses nothing.
export async function saveTypes(change) {
  const sent = sending();   // the list is read first
  const cur = await loadTypes();
  if (!cur.ok) return cur;
  const next = change(spoolTypes.list);
  const r = await api('/api/store?name=spooltypes', { types: next }, { sent });
  if (r.ok) spoolTypes.list = next;
  return r;
}
