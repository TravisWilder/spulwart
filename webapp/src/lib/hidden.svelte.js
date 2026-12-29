// Messages of the printer that were put away with the X: remembered per browser and printer, by their codes.
// Only what was shown is put away: a new message appears as usual, and one that was gone and comes back does, too.
const KEY = 'hms_hidden';
const read = () => { try { return JSON.parse(localStorage.getItem(KEY)) ?? {}; } catch { return {}; } };
const hidden = $state({ codes: read() });

function keep(printer, list) {
  hidden.codes = { ...hidden.codes, [printer]: list };
  try { localStorage.setItem(KEY, JSON.stringify(hidden.codes)); } catch { /* private window: until the page is closed */ }
}

export const isHidden = (printer, code) => !!hidden.codes[printer]?.includes(code);
export const hide = (printer, codes) => keep(printer, [...new Set([...(hidden.codes[printer] ?? []), ...codes])]);
export const showAgain = (printer) => keep(printer, []);
// reported: all codes the connected printer reports right now; the others are over and forgotten.
export function forgetGone(printer, reported) {
  const list = hidden.codes[printer] ?? [];
  const left = list.filter((c) => reported.includes(c));
  if (left.length < list.length) keep(printer, left);
}
