// Smart plug of the printer (Shelly): what is possible right now? Like core::plug on the device,
// which checks every request itself once more. Pure functions (tests/plug.test.mjs).

// plug: printer.plug or an entry of printer.ht_plugs (has unit) from /api/status. Possible buttons in display order.
export function plugActions(plug) {
  if (!plug?.known || plug.busy) return [];
  if (!plug.on) return ['on'];
  const a = plug.block ? [] : ['off'];
  if (plug.unit !== undefined) return a;   // that of an AMS can always go off, except while one on it is drying
  if (plug.after !== 'off') a.push('keep');
  else if (plug.block === 'printing') a.push('after');
  else if (['hot', 'drying'].includes(plug.block)) a.push('cool');
  return a;
}

// What "off after the print" is still waiting for: key of the text, '' = not set. after_dry: an AMS dries, or the
// automatic drying is not done yet (next stage, measurement).
export function afterNote(plug) {
  if (plug.after === 'wait_end') return plug.after_dry ? 'plug_after_dry_set' : 'plug_after_set';
  if (plug.after === 'wait_cool') return plug.after_dry ? 'plug_dry_set' : 'plug_cool_set';
  return '';
}

// Confirmation before turning off: keys of the texts. Without a connection nobody knows whether it is printing.
export function offQuestions(printer) {
  if (printer.link === 'online') return ['plug_ask'];
  const busy = ['RUNNING', 'PAUSE', 'PREPARE', 'SLICING'].includes(printer.job_state);
  return ['plug_ask', 'plug_ask_gone', ...(busy ? ['plug_ask_last'] : [])];
}
