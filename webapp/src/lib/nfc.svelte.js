// State of the NFC reader, fetched from the device about once a second (never several
// requests at once), as long as a view needs it and the page is visible.
import { api, poll } from './api.svelte.js';

export const nfc = $state({ data: null });

let users = 0;
let stop = null;

async function load() {
  const r = await api('/api/nfc', undefined, { timeout: 4000 });
  if (r.ok) nfc.data = r.data;
}

// Returns the unsubscribe function (for onMount).
export function watchNfc() {
  if (users++ === 0) stop = poll(load, 1000);
  return () => {
    if (--users === 0) {
      stop();
      stop = null;
    }
  };
}

// Last scanned tag, if it is at most maxAge seconds old.
export function recentTag(maxAge = 120) {
  const d = nfc.data;
  return d && d.uid && (d.present || d.age_s <= maxAge) ? d : null;
}
