// Automatic drying (core::autodry on the device): what the printer tile shows and offers.
// Pure functions (tests/autodry.test.mjs).

// The AMS of the printer in one phase, with what the texts need.
const inPhase = (printer, ...phases) => (printer.units ?? []).filter((u) => phases.includes(u.auto?.phase));

// Everything the notice shows; null = off, not connected (unless there is a schedule) or no AMS to watch.
// quiet: nothing needs the user, pending names the AMS that are too damp but not for long enough yet, damp the
// others whose humidity is red (dampness): with a small margin the schedule dries them before a suggestion comes.
export function autoState(printer) {
  const a = printer.dry_auto;
  const online = printer.link === 'online';
  if (!a?.on || (!online && !a.plan)) return null;
  const s = {
    due: inPhase(printer, 'due'),
    queued: inPhase(printer, 'queued'),
    heating: (printer.units ?? []).filter((u) => online && u.auto?.heating),
    cooling: inPhase(printer, 'cooling').filter((u) => online && u.auto.pass > 0),
    stuck: inPhase(printer, 'stuck'),
  };
  const active = s.queued.length > 0 || s.heating.length > 0;
  const pending = (printer.units ?? []).filter((u) => online && u.auto?.due_at);
  if (!active && !s.due.length && !s.cooling.length && !s.stuck.length) {
    const damp = (printer.units ?? []).filter((u) => online && !pending.includes(u) && dampness(printer, u)?.level === 'bad');
    return a.plan || (printer.units ?? []).some((u) => u.auto?.goal > 0) ? { quiet: true, pending, damp } : null;
  }
  // Why nothing is running although something is approved
  let wait = '';
  if (s.queued.length && !s.heating.length) {
    wait = a.wait_window ? 'window' : !online ? 'offline' : !a.ready ? 'busy' : s.queued.every((u) => u.dry?.why) ? 'blocked' : 'soon';
  }
  return { ...s, quiet: false, pending, active, wait };
}

// How damp an AMS is, for the color of its humidity: '' up to the target, 'warn' above it, 'bad' from the limit on.
// The limit is the one of the schedule if that dries by itself, otherwise the one from which drying is suggested.
// null = not watched (switched off, no spool inserted, "never dry") or no percentage reported.
const DUE_MARGIN = 10;   // core::autodry::kMargin on the device
export function dampness(printer, unit) {
  const a = printer.dry_auto, goal = unit.auto?.goal, rh = unit.humidity_pct;
  if (!a?.on || !(goal > 0) || rh === undefined) return null;
  const limit = goal + (a.plan === 'auto' ? a.margin : DUE_MARGIN);
  return { level: rh >= limit ? 'bad' : rh > goal ? 'warn' : '', goal, limit };
}

// --- Schedule. Times in minutes since midnight, days: bit 0 = Monday (core::night::Plan on the device).

// When the time window applies: { open, day, from, to } in milliseconds; day: today, tomorrow or later. null = no schedule.
export function planWindow(a, now) {
  if (!a?.plan || !a.from) return null;
  const from = a.from * 1000, midnight = new Date(now);
  midnight.setHours(24, 0, 0, 0);
  const next = midnight.getTime();
  midnight.setDate(midnight.getDate() + 1);
  return { open: now >= from, day: from < next ? 'today' : from < midnight.getTime() ? 'tomorrow' : 'later', from, to: a.to * 1000 };
}

export const MARGINS = [5, 10, 15, 20, 25, 30, 35, 40];   // percentage points above the target
export const toClock = (min) => `${String(Math.floor(min / 60)).padStart(2, '0')}:${String(min % 60).padStart(2, '0')}`;
export function fromClock(text) {
  const m = /^(\d\d?):(\d\d)/.exec(text ?? '');
  return m ? +m[1] * 60 + +m[2] : NaN;
}
// What the device would reject: key of the text, '' = fine.
export function planProblem(p) {
  if (!p.on) return '';
  const length = (p.to - p.from + 1440) % 1440;
  if (!(length === 0 ? false : length >= 180)) return 'plan_short';   // also when a time is missing
  return p.ask || p.days ? '' : 'plan_no_day';
}

// Choices for the target: by material, never, then percentages.
export const GOALS = [0, -1, ...Array.from({ length: 11 }, (_, i) => 10 + 5 * i)];

// Geometry of the humidity chart. h: reply of /api/drying/history (rh with null for gaps, heating 0/1,
// end = Unix time of the newest value), box: { w, h, left, top, bottom }. null = nothing to draw.
export function humidityChart(h, box, goal = 0) {
  const n = h?.rh?.length ?? 0;
  const known = (h?.rh ?? []).filter((v) => v !== null);
  if (n < 2 || known.length < 2) return null;
  const top = Math.min(100, Math.max(50, Math.ceil((Math.max(...known, goal) + 1) / 10) * 10));
  const x = (i) => box.left + (i * (box.w - box.left)) / (n - 1);
  const y = (v) => box.top + (1 - v / top) * (box.h - box.top - box.bottom);
  let line = '', pen = false;
  h.rh.forEach((v, i) => {
    if (v !== null) line += `${pen ? 'L' : 'M'}${x(i).toFixed(1)} ${y(v).toFixed(1)}`;
    pen = v !== null;
  });
  const heat = [];   // [from, to] in pixels
  for (let i = 0; i < n; i++) {
    if (!h.heating[i]) continue;
    let e = i;
    while (e + 1 < n && h.heating[e + 1]) e++;
    heat.push([x(i), Math.max(x(e), x(i) + 2)]);
    i = e;
  }
  const time = (i) => (h.end - (n - 1 - i) * h.step_s) * 1000;
  const days = [];   // midnight, local time
  for (let i = 1; i < n; i++) if (new Date(time(i)).getDate() !== new Date(time(i - 1)).getDate()) days.push({ x: x(i), time: time(i) });
  return { top, x, y, line, heat, days, time, n };
}

// Index of the value below the pointer.
export const nearest = (chart, box, px) =>
  Math.min(chart.n - 1, Math.max(0, Math.round(((px - box.left) / (box.w - box.left)) * (chart.n - 1))));
