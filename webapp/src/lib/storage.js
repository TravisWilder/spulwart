// Storage locations in the web app: occupancy and display. Pure functions (node --test).
// Same rules as on the device (core::Inventory): names are case-insensitive (ASCII),
// archived spools occupy nothing, and a place belongs to its spool even while the
// spool is in the AMS.

const fold = (x) => x.replace(/[A-Z]/g, (c) => c.toLowerCase());   // like strcasecmp: ASCII only
export const sameName = (a, b) => !!a && !!b && fold(a) === fold(b);

// Spools of a location, sorted by place (those without a place last, then by number).
export function spoolsAt(spools, name) {
  return spools
    .filter((s) => !s.archived && sameName(s.location, name))
    .sort((a, b) => (a.place || 1e9) - (b.place || 1e9) || a.id - b.id);
}

// Free place numbers of a location (ignoring the spool exceptId). [] for locations without numbers.
export function freePlaces(loc, spools, exceptId = 0) {
  if (!loc || !loc.places) return [];
  const used = new Set(spools
    .filter((s) => !s.archived && s.id !== exceptId && s.place > 0 && sameName(s.location, loc.name))
    .map((s) => s.place));
  const out = [];
  for (let p = 1; p <= loc.places; p++) if (!used.has(p)) out.push(p);
  return out;
}

// "1, 2, 5–9, 12" for a sorted list of place numbers.
export function ranges(list) {
  const parts = [];
  for (let i = 0; i < list.length; i++) {
    let j = i;
    while (j + 1 < list.length && list[j + 1] === list[j] + 1) j++;
    parts.push(j > i + 1 ? `${list[i]}–${list[j]}` : j === i + 1 ? `${list[i]}, ${list[j]}` : `${list[i]}`);
    i = j;
  }
  return parts.join(', ');
}

// Where is the spool? kind: 'ams' (slot = name of the slot), 'out' (has a location but is not there),
// 'stored' (at its location), 'none' (no location).
export function whereIs(s, slotName) {
  if (slotName) return { kind: 'ams', slot: slotName };
  if (s.out && s.location) return { kind: 'out' };
  if (s.location) return { kind: 'stored' };
  return { kind: 'none' };
}

// Spool -> name of the AMS slot, from the reply of /api/ams (assignments of all printers).
export const slotMap = (ams) => Object.fromEntries((ams?.assigned ?? []).map((a) => [a.spool_id, a.name]));
