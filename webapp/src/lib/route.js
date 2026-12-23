// Addresses of the views in the hash: #inventory, #settings/update, #settings/printer/0, #spool=17, #location=Regal%20A.
export const settingsTabs = ['general', 'network', 'printer', 'scale', 'light', 'ha', 'access', 'backup', 'update', 'log'];

// Up to 0.17, backup and update were tabs of their own: old bookmarks still work.
const moved = { backup: 'backup', update: 'update' };

// Tabs of the printer settings: 'all' (what applies to every printer), one per printer id, 'new' (add one).
export const settingsHash = (sub, part = '') => `#settings/${sub}${sub === 'printer' && part !== '' ? `/${part}` : ''}`;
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

// Filter from #inventory/<filter> (links from the overview), null = none.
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
  if (tab === 'settings' && settingsTabs.includes(sub)) return sub === 'printer' && /^(all|new|\d+)$/.test(part) ? { tab, sub, part } : { tab, sub };
  return { tab };
}
