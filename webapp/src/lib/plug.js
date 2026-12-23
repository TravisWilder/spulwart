// Smart plug of the printer (Shelly): what is possible right now? Like core::plug on the device,
// which checks every request itself once more. Pure functions (tests/plug.test.mjs).

// plug: printer.plug from /api/status. Possible buttons in display order.
export function plugActions(plug) {
  if (!plug?.known || plug.busy) return [];
  if (!plug.on) return ['on'];
  const a = plug.block ? [] : ['off'];
  if (plug.after !== 'off') a.push('keep');
  else if (plug.block === 'printing') a.push('after');
  else if (['hot', 'drying'].includes(plug.block)) a.push('cool');
  return a;
}

// Confirmation before turning off: keys of the texts. Without a connection nobody knows whether it is printing.
export function offQuestions(printer) {
  if (printer.link === 'online') return ['plug_ask'];
  const busy = ['RUNNING', 'PAUSE', 'PREPARE', 'SLICING'].includes(printer.job_state);
  return ['plug_ask', 'plug_ask_gone', ...(busy ? ['plug_ask_last'] : [])];
}
