// Addresses of the views in the hash: #inventory, #settings/update, #settings/general/display, #settings/printer/0, #spool=17, #location=Regal%20A.
export const settingsTabs = ['general', 'network', 'printer', 'scale', 'apis', 'backup', 'update', 'log', 'info'];
// Tabs with fixed tabs of their own; those of 'printer' depend on the printers (printerTab).
export const settingsParts = { general: ['web', 'display', 'language', 'spools'], apis: ['keys', 'ha', 'light'] };

// Up to 0.17, backup and update were tabs of their own: old bookmarks still work.
const moved = { backup: 'backup', update: 'update' };
// Up to 0.40, these three were tabs of their own.
const movedSub = { access: ['apis', 'keys'], ha: ['apis', 'ha'], light: ['apis', 'light'] };

const hasPart = (sub, part) => (sub === 'printer' ? /^(all|new|\d+)$/.test(part) : !!settingsParts[sub]?.includes(part));

// Tabs of the printer settings: 'all' (what applies to every printer), one per printer id, 'new' (add one).
export const settingsHash = (sub, part = '') => `#settings/${sub}${hasPart(sub, part) ? `/${part}` : ''}`;
// The fixed tab to show: the first one without an address.
export const settingsPart = (sub, part) => (hasPart(sub, part) ? part : settingsParts[sub]?.[0] ?? '');
// The tab to show: without an address, or if that printer is gone, the first one; without any printer the form.
export function printerTab(part, list) {
  if (part === 'new' || (!list.length && part !== 'all')) return 'new';
  return list.find((p) => String(p.id) === part)?.id ?? 'all';
}

// Name of the location from #location=…, null = not such an address (or broken).
export function locationOf(hash) {
  const m = hash.match(/^#location=(.+)$/);
  if (!m) return null;
  try { return decodeURIComponent(m[1]); } catch { return null; }
}

// Filter from #inventory/<filter> (links from the statistics), null = none.
export function filterOf(hash) {
  const m = hash.match(/^#inventory\/(.+)$/);
  if (!m) return null;
  try { return decodeURIComponent(m[1]); } catch { return null; }
}
export const filterHash = (q) => `#inventory/${encodeURIComponent(q)}`;

// Returns { tab, sub?, part? } or null (unknown: the view stays as it is).
export function parseHash(hash, tabs) {
  const h = hash.replace(/^#/, '');
  if (/^spool=\d+$/.test(h)) return { tab: 'inventory' };
  if (/^location=/.test(h)) return { tab: 'storage' };   // address from a location tag
  if (Object.hasOwn(moved, h)) return { tab: 'settings', sub: moved[h] };
  const [tab, sub, part] = h.split('/');
  if (!tabs.includes(tab)) return null;
  if (tab === 'settings' && Object.hasOwn(movedSub, sub ?? '')) return { tab, sub: movedSub[sub][0], part: movedSub[sub][1] };
  if (tab === 'settings' && settingsTabs.includes(sub)) return hasPart(sub, part) ? { tab, sub, part } : { tab, sub };
  return { tab };
}
