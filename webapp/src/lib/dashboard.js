// Charts of the overview: group spools by a field.
// Plain JavaScript (tests/filter.test.mjs).
import { parseFilter, quote, colorFamily } from './filter.js';
import { countOf, worthOf } from './spools.js';

// Field -> title and name in the filter
export const FIELDS = {
  material: { title: 'col_material', filter: 'material' }, subtype: { title: 'csv_subtype', filter: 'subtype' },
  brand: { title: 'col_brand', filter: 'brand' }, color: { title: 'col_color', filter: 'color' },
  location: { title: 'col_location', filter: 'location' }, label: { title: 'label_g', filter: 'label' },
};
// Value per group
export const MEASURES = {
  left: { title: 'ms_left', kg: true, of: (s) => (s.remaining_g > 0 ? s.remaining_g * countOf(s) : 0) },
  count: { title: 'ms_count', of: countOf },
  value: { title: 'ms_value', money: true, of: worthOf },
  printed: { title: 'ms_printed', kg: true, of: (s) => s.printed_g ?? 0 },
};
export const DEFAULT_CHARTS = [{ field: 'material', measure: 'left' }, { field: 'brand', measure: 'left' }, { field: 'location', measure: 'left' }];
export const MAX_CHARTS = 12;

export function validCharts(list) {
  if (!Array.isArray(list)) return DEFAULT_CHARTS;
  return list
    .filter((c) => c && Object.hasOwn(FIELDS, c.field) && Object.hasOwn(MEASURES, c.measure))
    .slice(0, MAX_CHARTS)
    .map((c) => ({ field: c.field, measure: c.measure, ...(c.q ? { q: String(c.q).slice(0, 200) } : {}), ...(c.top > 0 ? { top: Math.min(50, Math.floor(c.top)) } : {}) }));
}

const keyOf = {
  color: (s) => (s.colors?.length > 1 ? 'multi' : colorFamily(s.colors?.[0]) ?? ''),
  label: (s) => (s.label_g > 0 ? `${s.label_g} g` : ''),
};

// Rows { key, count, value, q }, largest first; q opens the list with exactly these spools.
// Whatever goes beyond `top` is combined into one row { rest: true }.
export function chartRows(spools, chart, ctx = {}) {
  const { test } = parseFilter(chart.q);
  const { of } = MEASURES[chart.measure];
  const key = keyOf[chart.field] ?? ((s) => s[chart.field] || '');
  const m = new Map();
  for (const s of spools) {
    if (s.archived || !test(s, ctx)) continue;
    const k = key(s), r = m.get(k) ?? { key: k, count: 0, value: 0 };
    r.count += countOf(s);
    r.value += of(s);
    m.set(k, r);
  }
  const name = FIELDS[chart.field].filter;
  const rows = [...m.values()].sort((a, b) => b.value - a.value || b.count - a.count || a.key.localeCompare(b.key));
  for (const r of rows) {
    const own = r.key === '' ? `no:${name}` : chart.field === 'color' && r.key === 'multi' ? 'is:multicolor'
      : chart.field === 'label' ? `label=${parseInt(r.key)}` : chart.field === 'color' ? `color:${r.key}` : `${name}=${quote(r.key)}`;
    r.q = [chart.q, own].filter(Boolean).join(' ');
  }
  const top = chart.top || rows.length;
  if (rows.length <= top) return rows;
  const rest = rows.slice(top);
  return [...rows.slice(0, top), { rest: true, key: '', n: rest.length, count: rest.reduce((a, r) => a + r.count, 0), value: rest.reduce((a, r) => a + r.value, 0) }];
}
