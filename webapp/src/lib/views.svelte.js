// Saved views, columns, charts, limits, currency and label settings: stored on the device so that all browsers
// show the same (/api/store?name=views).
import { api } from './api.svelte.js';
import { fmt } from './i18n.svelte.js';
import { validLimits } from './care.js';
import { validColumns } from './columns.js';
import { validCharts } from './dashboard.js';
import { validLabel } from './labels.js';
import { validCurrency } from './spools.js';

export const MAX_VIEWS = 20;
export const views = $state({ loaded: false, list: [], columns: validColumns(), charts: validCharts(), low: 150, care: validLimits(),
  currency: validCurrency(), label: validLabel() });

// Check stored data: if something is missing or broken, the default applies.
export function readViews(d) {
  const low = Number(d?.low ?? localStorage.getItem('low_g'));   // remembered per browser up to 0.26
  return {
    list: (Array.isArray(d?.views) ? d.views : [])
      .filter((v) => v && typeof v.name === 'string' && v.name)
      .slice(0, MAX_VIEWS)
      .map((v) => ({ name: v.name.slice(0, 40), q: String(v.q ?? '').slice(0, 200), archived: !!v.archived, sort: { key: String(v.sort?.key ?? 'id'), dir: v.sort?.dir === -1 ? -1 : 1 } })),
    columns: validColumns(d?.columns),
    charts: validCharts(d?.charts),
    low: low > 0 && low <= 5000 ? low : 150,
    care: validLimits(d?.care),
    currency: validCurrency(d?.currency),
    label: validLabel(d?.label),
  };
}

export const money = (v) => `${fmt(v, 2)} ${views.currency}`;

export async function loadViews() {
  const r = await api('/api/store?name=views');
  if (r.ok) Object.assign(views, readViews(r.data), { loaded: true });
}

// Replaces everything; fetches the device's state first so that a second browser loses nothing.
// change(views) returns the changed fields, computed from that state. Only one save at a time,
// otherwise a quick second click would overwrite the first.
let last = Promise.resolve();
export function saveViews(change) {
  const run = last.then(() => save(change));
  last = run.catch(() => {});
  return run;
}
async function save(change) {
  const cur = await api('/api/store?name=views');
  if (!cur.ok) return cur;
  Object.assign(views, readViews(cur.data), { loaded: true });
  Object.assign(views, change(views));
  return api('/api/store?name=views', { views: views.list, columns: views.columns, charts: views.charts, low: views.low, care: views.care, currency: views.currency, label: views.label });
}
