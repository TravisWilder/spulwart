// Shelf light: "Show" buttons exist only if it is set up and the location has LEDs.
import { api } from './api.svelte.js';
import { t } from './i18n.svelte.js';
import { sameName } from './storage.js';

export const light = $state({ on: false, names: [] });

// Take over the response of /api/locations.
export function setLight(data) {
  light.on = !!data.light;
  light.names = data.locations.filter((l) => l.led_count > 0).map((l) => l.name);
}

export const canShow = (s) => light.on && !s.archived && !s.out && light.names.some((n) => sameName(n, s.location));

// Returns an error text or ''.
export async function show(what) {
  const r = await api('/api/light/show', what);
  if (!r.ok) return t(r.data.error || 'failed');
  // The device only knows after a moment whether WLED responds.
  await new Promise((d) => setTimeout(d, 1200));
  const s = await api('/api/light', undefined, { timeout: 5000 });
  return s.ok && s.data.error ? t(s.data.error) : '';
}
