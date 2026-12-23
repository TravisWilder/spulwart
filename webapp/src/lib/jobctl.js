// Which control commands fit the state of the print? Like core::jobctl::allowed on the device,
// which checks every request itself once more.
export function actionsFor(state) {
  if (state === 'RUNNING') return ['pause', 'stop'];
  if (state === 'PAUSE') return ['resume', 'stop'];
  if (state === 'PREPARE' || state === 'SLICING') return ['stop'];
  return [];
}

// Status of the reply to a command sent. waiting: { base, until }, base = cmd_seq before.
export function replyState(waiting, printer, now) {
  if ((printer.cmd_seq ?? 0) !== waiting.base) return printer.last_cmd_result === 'success' ? 'ok' : 'failed';
  return now < waiting.until ? 'waiting' : 'none';
}

// End of the print: only the time on the same day, otherwise with the date. Both values in the
// local time of the device ("2026-01-31 12:34[:56]"). Empty = unknown.
export function finishText(finish, deviceTime, lang) {
  const m = /^(\d+)-(\d+)-(\d+) (\d+):(\d+)/.exec(finish || '');
  if (!m) return '';
  const d = new Date(+m[1], m[2] - 1, +m[3], +m[4], +m[5]);
  const sameDay = (deviceTime || '').slice(0, 10) === finish.slice(0, 10);
  return d.toLocaleString(lang, sameDay ? { timeStyle: 'short' }
    : { weekday: 'short', day: 'numeric', month: 'numeric', hour: '2-digit', minute: '2-digit' });
}
