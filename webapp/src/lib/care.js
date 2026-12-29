// When does a spool need drying again? Plain JavaScript (tests/care.test.mjs).
// The device stores when it was dried and how long it has been in dry air since (core/care.hpp);
// time in dry air counts only by a quarter. The limits in days belong to the user.
import { isStock } from './spools.js';

const DAY = 86400;
const DRY_PART = 4;

// Material groups with their first limits in days [yellow, red]: a rough guide, the more a material
// soaks up moisture the shorter. pla also covers everything that is not listed.
export const GROUPS = { nylon: [7, 14], petg: [30, 60], abs: [60, 120], pla: [90, 180] };
const PREFIXES = [['nylon', /^(PA|PPA|PVA|BVOH|PEBA)/i], ['petg', /^(PET|PC|TPU|TPE|TPC|PVB)/i], ['abs', /^(ABS|ASA|HIPS|PP)/i]];
export const groupOf = (material) => PREFIXES.find(([, re]) => re.test(material ?? ''))?.[0] ?? 'pla';

// Stored limits: whole days, red not before yellow; otherwise the first limits apply.
export function validLimits(d) {
  return Object.fromEntries(Object.entries(GROUPS).map(([k, first]) => {
    const [a, b] = Array.isArray(d?.[k]) ? d[k].map(Number) : [];
    return [k, Number.isInteger(a) && Number.isInteger(b) && a >= 1 && b >= a && b <= 3650 ? [a, b] : first];
  }));
}

// { days, counted }: days since the drying, and as how many they count. null = never dried.
export function dryAge(s, now = Date.now() / 1000) {
  if (!(s.dried > 0)) return null;
  const all = Math.max(0, now - s.dried);
  const kept = Math.min(all, (s.kept_min ?? 0) * 60 + (s.dry_from > 0 ? Math.max(0, now - s.dry_from) : 0));
  return { days: Math.floor(all / DAY), counted: Math.floor((all - kept + kept / DRY_PART) / DAY) };
}

// 'ok', 'soon' (yellow), 'due' (red); '' = never dried, used up or a stock of unopened spools.
export function dryState(s, limits, now) {
  const age = s.archived || isStock(s) ? null : dryAge(s, now);
  if (!age) return '';
  const [soon, due] = (limits ?? GROUPS)[groupOf(s.material)];
  return age.counted >= due ? 'due' : age.counted >= soon ? 'soon' : 'ok';
}

// In use, but nobody knows when it was dried: no traffic light, so it needs a mention of its own.
// The filter finds the same spools in the inventory (tests/care.test.mjs compares both).
export const isUndated = (s) => !s.archived && !isStock(s) && !(s.dried > 0);
export const UNDATED = { de: 'ohne:getrocknet -ist:vorrat', en: 'no:dried -is:stock' };

// One line for tooltip and dialog; t: translation.
export function dryText(s, t, now) {
  const age = dryAge(s, now);
  if (!age) return t('care_never');
  const text = age.days === 0 ? t('care_today') : t(age.days === 1 ? 'care_day' : 'care_days', { n: age.days });
  return age.counted < age.days ? `${text}, ${t(age.counted === 1 ? 'care_counts_day' : 'care_counts', { n: age.counted })}` : text;
}

// Date field "2026-12-24" <-> Unix time. Noon, so that no time zone moves the day; never in the future.
export function dayOf(unix) {
  if (!(unix > 0)) return '';
  const d = new Date(unix * 1000), p = (n) => String(n).padStart(2, '0');
  return `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())}`;
}
export function unixOf(day, now = Date.now() / 1000) {
  const m = /^(\d{4})-(\d{2})-(\d{2})$/.exec(day ?? '');
  return m ? Math.floor(Math.min(now, new Date(+m[1], m[2] - 1, +m[3], 12).getTime() / 1000)) : 0;
}
