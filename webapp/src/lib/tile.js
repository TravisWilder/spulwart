// Printer view (status page): what a slot, an AMS and the header show. Pure functions (tests/tile.test.mjs).

// Names as on the printer's display, the same as core/slot.hpp in the firmware: AMS-A, AMS HT-A.
export const unitName = (id) => `${id >= 128 ? 'AMS HT' : 'AMS'}-${String.fromCharCode(65 + (id % 128) % 26)}`;

const percent = (v) => Math.min(100, Math.max(0, Math.round(v)));

// Is there a spool to show? What the printer reports, or one that lies in an AMS HT without being fed: it is
// turned while drying, but the printer calls the slot empty (material and color come from the spool then).
export const shows = (tr) => !!(tr.loaded || tr.unfed);

// A slot from /api/ams (with the whole spool) as /api/status names its fields; spool: null = none assigned.
export function tileOf(tr, spool) {
  if (!spool) return tr;
  const tile = { ...tr, spool_id: spool.id, spool_color: spool.color_name };
  if (spool.remaining_g >= 0) Object.assign(tile, { spool_g: spool.remaining_g, spool_est: spool.empty_est });
  if (spool.label_g > 0) tile.spool_full = spool.label_g;
  if (tr.unfed) Object.assign(tile, { material: spool.material, color: spool.colors?.[0] });
  return tile;
}

// How full the spool in a slot is, in percent: by its weight, otherwise what the printer reports; null = unknown.
export function levelOf(tr) {
  if (tr.spool_g !== undefined && tr.spool_full > 0) return percent((tr.spool_g * 100) / tr.spool_full);
  return tr.remain_pct === undefined ? null : percent(tr.remain_pct);
}

// "612 g", "≈ 190 g" (empty weight estimated), "40 %" or ''.
export function amountOf(tr) {
  if (tr.spool_g !== undefined) return `${tr.spool_est ? '≈ ' : ''}${tr.spool_g} g`;
  return tr.remain_pct === undefined ? '' : `${tr.remain_pct} %`;
}

// Running out: below the user's limit (grams), without a weight below a tenth.
export const isLow = (tr, limit) => (tr.spool_g !== undefined ? tr.spool_g < limit : tr.remain_pct !== undefined && tr.remain_pct < 10);

// How much of the drying is done, in percent; null = not drying or unknown.
export const dryDone = (dry) => (dry?.left_min && dry.set_hours ? percent(100 - (dry.left_min * 100) / (dry.set_hours * 60)) : null);

// Temperatures in display order: [key of the text, degrees, target while heating (else undefined)].
export const tempsOf = (temps, targets) => ['nozzle_left', 'nozzle_right', 'nozzle', 'bed', 'chamber'].filter((k) => temps?.[k] >= 0).map((k) => [k, temps[k], targets?.[k]]);
