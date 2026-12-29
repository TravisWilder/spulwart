// Columns of the spool list: title (key in i18n), value for sorting, kind of display.
// Number and buttons are always there. Plain JavaScript (tests/filter.test.mjs).
import { countOf } from './spools.js';

const g = (v) => (v >= 0 ? v : null);
export const COLUMNS = {
  color: { title: 'col_color' },
  material: { title: 'col_material', value: (s) => s.material },
  brand: { title: 'col_brand', value: (s) => s.brand },
  color_name: { title: 'col_name', value: (s) => s.color_name },
  remaining_g: { title: 'col_remaining', num: true, value: (s) => g(s.remaining_g) },
  // Where it is right now: its AMS slot, otherwise its storage location. (Up to 0.45.10 `location` was only the
  // latter and `slot` a column of its own: a saved selection shows the one column by itself.)
  location: { title: 'col_where', value: (s, slots) => slots[s.id] || s.location },
  storage: { title: 'col_location', value: (s) => s.location },
  count: { title: 'csv_count', num: true, value: countOf },
  label_g: { title: 'label_g', num: true, unit: ' g', value: (s) => g(s.label_g) },
  empty_g: { title: 'empty_g', num: true, unit: ' g', value: (s) => g(s.empty_g) },
  gross_g: { title: 'gross_g', num: true, unit: ' g', value: (s) => g(s.gross_g) },
  used_g: { title: 'csv_used', num: true, unit: ' g', digits: 1, value: (s) => s.used_g ?? 0 },
  printed_g: { title: 'csv_printed', num: true, unit: ' g', digits: 1, value: (s) => s.printed_g ?? 0 },
  price: { title: 'price', num: true, digits: 2, money: true, value: (s) => (s.price > 0 ? s.price : null) },
  td: { title: 'td', num: true, digits: 1, value: (s) => (s.td > 0 ? s.td : null) },
  nozzle: { title: 'col_nozzle', num: true, unit: ' °C', value: (s) => s.nozzle_max_c || null },
  profile: { title: 'col_profile', value: (s) => s.slicer_profile },
  note: { title: 'note', value: (s) => s.note },
  dried: { title: 'col_dried', num: true, date: true, value: (s) => s.dried || null },
  used_at: { title: 'col_used_at', num: true, date: true, value: (s) => s.used_at || null },
  created: { title: 'csv_created', num: true, date: true, value: (s) => s.created || null },
  updated: { title: 'col_updated', num: true, date: true, value: (s) => s.updated || null },
};
export const DEFAULT_COLUMNS = ['color', 'material', 'brand', 'color_name', 'remaining_g', 'location'];

// Saved selection: only known columns, without duplicates, in a fixed order.
export function validColumns(list) {
  if (!Array.isArray(list)) return DEFAULT_COLUMNS;
  return Object.keys(COLUMNS).filter((k) => list.includes(k));
}

// Saved sort order: the column of the AMS slots is part of `location` now.
export const validSort = (sort) => ({ key: sort?.key === 'slot' ? 'location' : String(sort?.key ?? 'id'), dir: sort?.dir === -1 ? -1 : 1 });

// Sort; unknown values are always at the end.
export function sortSpools(list, { key, dir }, slots = {}) {
  const f = key === 'id' ? (s) => s.id : (COLUMNS[key]?.value ?? ((s) => s.id));
  return [...list].sort((a, b) => {
    const x = f(a, slots), y = f(b, slots);
    const ex = x === null || x === undefined || x === '', ey = y === null || y === undefined || y === '';
    if (ex || ey) return ex - ey || a.id - b.id;
    const c = typeof x === 'number' ? x - y : String(x).localeCompare(String(y), undefined, { sensitivity: 'base', numeric: true });
    return c * dir || a.id - b.id;
  });
}
