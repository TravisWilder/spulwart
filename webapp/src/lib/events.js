// Events of the device as a readable line. Pure functions (tests/events.test.mjs).

// Time of day; before the device clock was set, calculated back from the uptime.
export function eventTime(e, uptime, nowMs) {
  const d = new Date(e.time ? e.time * 1000 : nowMs - (uptime - e.up) * 1000);
  const p = (n) => String(n).padStart(2, '0');
  return `${p(d.getDate())}.${p(d.getMonth() + 1)}. ${p(d.getHours())}:${p(d.getMinutes())}:${p(d.getSeconds())}`;
}

// t: translation, fmt: number in the language of the UI.
export function eventText(e, t, fmt) {
  const finish = (line) => (e.printer ? `P${e.printer + 1}: ${line}` : line);   // the first printer stays without a number
  const known = (key, fallback) => (t(key) !== key ? t(key) : fallback);
  let v = e.value ?? 0;
  if (e.kind === 'used') v = fmt(v / 10, 1);
  if (e.kind === 'dry_start') v = v ? ` (${v} °C)` : '';
  if (e.kind === 'refill' && !e.spool) return finish(t('ev_refill_none', { slot: e.slot ?? '', v }));
  let text = e.text ?? '';
  if (e.kind === 'boot') text = known(`ev_boot_${text}`, text);
  if (e.kind === 'job_end') text = known(`ev_job_${text}`, text);
  if (e.kind === 'command' && text === 'success') text = t('ev_command_ok');
  if (e.kind.startsWith('plug_') && text) text = ` ${known(`ev_plug_by_${text}`, text)}`;
  const ht = e.kind.startsWith('plug_') && v >= 128;   // plug of an AMS HT
  const line = t(`ev_${e.kind}${ht ? '_ht' : ''}`, { id: e.spool ?? 0, slot: e.slot ?? '', v: ht ? v - 127 : v, text });
  return finish(line);
}
