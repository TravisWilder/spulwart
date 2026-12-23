// Multiple printers: the list from the device and the selected one (remembered by the browser).
// With one printer none of this is visible, the URLs stay as they are.
import { withPrinter, choose } from './printers.js';

export const printers = $state({ list: [], id: Number(localStorage.getItem('printer')) || 0 });

export const several = () => printers.list.length > 1;
export const current = () => printers.list.find((p) => p.id === printers.id);
export const at = (path) => withPrinter(path, printers.id);

export function select(id) {
  if (id === printers.id) return;
  printers.id = id;
  localStorage.setItem('printer', String(id));
}

// Take over the list from /api/status or /api/ams; if the selected printer is gone, the first one is used.
export function setList(list) {
  if (!list) return;
  printers.list = list;
  select(choose(list, printers.id));
}
