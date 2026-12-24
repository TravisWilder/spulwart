// Pure functions for multiple printers (tests/printers.test.mjs).

// URL for a printer; the first one (0) needs no parameter.
export const withPrinter = (path, id) => (id > 0 ? `${path}${path.includes('?') ? '&' : '?'}printer=${id}` : path);

// Selected printer as long as it exists, otherwise the first one set up.
export const choose = (list, id) => (list.some((p) => p.id === id) ? id : list[0]?.id ?? 0);

// State as a color: bad = not connected, warn = printer message or paused. A cancelled print (FAILED) is
// not an error of the printer.
export function lamp(p) {
  if (p.link !== 'online') return 'bad';
  return p.problem || p.job_state === 'PAUSE' ? 'warn' : 'ok';
}
