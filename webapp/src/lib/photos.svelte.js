// What the pictures of empty spools need: the repository of this firmware (asked once per page load) and the list
// in it (only when a picture is chosen). GitHub learns neither the device's address nor a cookie.
import { api } from './api.svelte.js';
import { photoBase } from './photos.js';

export const repo = $state({ source: '' });
let asked = null;
export function loadRepo() {
  asked ??= api('/api/update').then((r) => {
    if (r.ok) repo.source = r.data.default_url ?? '';
    else asked = null;
  });
  return asked;
}

export const photoList = $state({ phase: '', data: null });   // phase: '', loading, ready, failed
export async function loadPhotoList() {
  if (photoList.phase === 'loading' || photoList.phase === 'ready') return;
  photoList.phase = 'loading';
  try {
    await loadRepo();
    const r = await fetch(`${photoBase(repo.source)}spools.json`, { credentials: 'omit', referrerPolicy: 'no-referrer', signal: AbortSignal.timeout(10000) });
    if (!r.ok) throw new Error(String(r.status));
    photoList.data = await r.json();
    photoList.phase = 'ready';
  } catch {
    photoList.phase = 'failed';
  }
}
