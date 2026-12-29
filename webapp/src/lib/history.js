// History of a spool (/api/spool/history) as readable lines. Pure functions (tests/history.test.mjs).

// Buttons above the list: which kinds belong to them.
export const GROUPS = {
  use: ['created', 'taken_off', 'weighed', 'weigh_undone', 'adjusted', 'printed', 'emptied', 'reused'],
  dry: ['dried', 'stay', 'unloaded'],
  place: ['created', 'taken_off', 'moved', 'stored', 'loaded', 'unloaded'],
};
export const inGroup = (e, group) => !group || (GROUPS[group].includes(e.kind) && (group !== 'dry' || e.kind === 'dried' || e.rh_avg !== undefined));

// The newest first. A spool that is put away leaves the AMS in the same moment: that came before it.
export function newestFirst(entries) {
  const list = [...entries];
  for (let i = 1; i < list.length; i++) {
    const [a, b] = [list[i - 1], list[i]];
    if (b.kind === 'unloaded' && ['stored', 'moved'].includes(a.kind) && Math.abs((b.time ?? 0) - (a.time ?? 0)) <= 5) [list[i - 1], list[i]] = [b, a];
  }
  return list.reverse();
}

// "12 min", "1 h 10 min", "30 h", "6 Tagen"
export function duration(min, t) {
  if (min >= 48 * 60) return t('hist_days', { n: Math.round(min / 1440) });
  if (min < 60) return `${min} min`;
  return `${Math.floor(min / 60)} h${min % 60 && min < 600 ? ` ${min % 60} min` : ''}`;
}

// One entry: { title, what, detail, change, left, warn }. t: translation, fmt: number in the language of the UI,
// day: date from a Unix time.
export function historyLine(e, t, fmt, day) {
  const spot = (name, place) => (name ? name + (place ? ` · ${t('loc_place_n', { n: place })}` : '') : '');
  const to = spot(e.to, e.place), from = spot(e.from, e.from_place);
  const outside = !!e.where && !e.ams;                 // the external spool holder
  const slot = e.where ? (outside ? e.where : t('hist_slot', { slot: e.where })) : '';
  const list = (...parts) => parts.filter(Boolean).join(' · ');
  const damp = e.rh_avg === undefined ? '' : e.rh_min === e.rh_max ? t('hist_rh_one', { v: e.rh_avg }) : t('hist_rh', { min: e.rh_min, max: e.rh_max, avg: e.rh_avg });
  const grams = (g) => `${g < 0 ? '−' : g > 0 ? '+' : '±'}${fmt(Math.abs(g), Math.abs(g) < 10 && g % 1 ? 1 : 0)} g`;
  const out = { title: t(`hist_${e.kind}`), what: '', detail: '', change: e.delta_g === undefined ? '' : grams(e.delta_g), left: e.left_g === undefined ? '' : `${fmt(e.left_g)} g`, warn: false };
  const least = (text) => (e.at_least ? t('hist_at_least', { t: text }) : text);
  const n = Math.abs(Math.round(e.delta_g ?? 0));
  switch (e.kind) {
    case 'created':
      out.what = e.count > 1 ? t('hist_new_stock', { n: e.count }) : t('hist_new');
      out.detail = to;
      break;
    case 'taken_off':
      out.what = t('hist_from_stock', { id: e.spool });
      out.detail = to;
      break;
    case 'split':
      out.what = `#${e.spool}`;
      out.detail = t(e.count === 1 ? 'hist_split_one' : 'hist_split_left', { n: e.count });
      break;
    case 'weighed':
      out.what = t('hist_gross', { g: fmt(e.gross_g) });
      out.detail = e.delta_g === undefined ? '' : n === 0 ? t('hist_as_expected') : t(e.delta_g < 0 ? 'hist_less' : 'hist_more', { g: fmt(n) });
      break;
    case 'adjusted':
      out.detail = t('hist_adjusted_why');
      break;
    case 'printed': {
      out.what = e.name ?? '';
      const end = e.failed ? (e.layer ? t(e.layers ? 'hist_failed_at' : 'hist_failed_layer', { a: e.layer, b: e.layers }) : t('hist_failed')) : e.end_unknown ? '' : t('hist_finished');
      out.detail = list(end, slot, e.refill && t('hist_refill'), e.ran_out && t('hist_ran_out'), e.unknown && t('hist_unknown'), e.estimated && t('hist_estimated'));
      break;
    }
    case 'moved':
      out.what = from && to ? `${from} → ${to}` : to || t('hist_nowhere', { from });
      break;
    case 'stored':
      out.what = to;
      break;
    case 'loaded':
      if (outside) out.title = t('hist_loaded_ext');
      out.what = slot;
      out.detail = from && t('hist_from', { from });
      break;
    case 'unloaded':
      if (outside) out.title = t('hist_unloaded_ext');
      out.what = e.minutes === undefined ? slot : t('hist_after_in', { t: least(duration(e.minutes, t)), slot: e.where });
      out.detail = damp;
      break;
    case 'stay':
      if (outside) out.title = t('hist_stay_ext');
      out.what = e.minutes === undefined ? slot : t('hist_since_in', { t: least(duration(e.minutes, t)), slot: e.where });
      out.detail = e.minutes === undefined ? t('hist_before') : damp;
      break;
    case 'dried': {
      if (e.by_hand) {
        out.title = t('hist_dried_hand');
        out.what = t('hist_on_day', { d: day(e.dried) });
        break;
      }
      const temp = e.temp ? ` ${t('hist_at_temp', { c: e.temp })}` : '';
      const rh = e.rh_before === undefined && e.rh_after === undefined ? '' : e.rh_after === undefined ? t('hist_rh_from', { a: e.rh_before })
        : e.rh_before === undefined ? t('hist_rh_to', { b: e.rh_after }) : t('hist_rh_change', { a: e.rh_before, b: e.rh_after });
      out.warn = !!(e.too_short || e.too_cold);
      if (e.too_short) out.title = t('hist_dry_stopped');
      if (e.too_cold) out.title = t('hist_dry_cold');
      const time = least(duration(e.minutes ?? 0, t));
      out.what = e.too_short ? t('hist_after', { t: time }) : time + temp;
      out.detail = list(e.ams + (e.too_short && e.temp ? `, ${e.temp}°` : ''), rh, out.warn && t(e.too_short ? 'hist_too_short' : 'hist_too_cold'));
      break;
    }
    case 'emptied':
      out.detail = e.left_g > 0 ? t('hist_emptied_left', { g: fmt(e.left_g) }) : '';
      out.left = '';
      break;
    case 'counted':
      out.what = t('hist_count', { a: e.count_before, b: e.count });
      break;
  }
  return out;
}

// Rows for the list: the day stands only in its first row.
export function historyRows(entries, group, { t, fmt, lang, now = Date.now() }) {
  const year = new Date(now).getFullYear();
  const day = (unix) => new Date(unix * 1000).toLocaleDateString(lang, { day: '2-digit', month: '2-digit', year: 'numeric' });
  const short = (d) => d.toLocaleDateString(lang, { day: '2-digit', month: '2-digit', ...(d.getFullYear() === year ? {} : { year: '2-digit' }) });
  let last = null;
  return newestFirst(entries).filter((e) => inGroup(e, group)).map((e) => {
    const d = e.time ? new Date(e.time * 1000) : null;
    const text = d ? short(d) : '–';
    const first = text !== last;
    last = text;
    return { ...historyLine(e, t, fmt, day), day: first ? text : '', time: d ? d.toLocaleTimeString(lang, { hour: '2-digit', minute: '2-digit' }) : '', full: d ? d.toLocaleString(lang) : '' };
  });
}
