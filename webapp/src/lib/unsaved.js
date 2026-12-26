// Input in forms that is still on the page and was not saved: in that case the page does not reload by itself
// after an update (UpdateBar.svelte). Input counts as saved as soon as the device has accepted the request
// its form (or the field itself, if it saves on every change) sent: api() asks `sending` before, `saved` after.
const touched = new Map();   // field -> number of its latest input
let count = 0;
let source = null;           // form or field whose event is being handled right now

function from(el) {
  source = el;
  setTimeout(() => { if (source === el) source = null; });
}

document.addEventListener('input', (e) => { if (e.target.closest?.('form')) touched.set(e.target, ++count); }, true);
document.addEventListener('change', (e) => from(e.target), true);
document.addEventListener('submit', (e) => from(e.target), true);

// What a request sent now would save. Only right inside the event, before the first await.
export const sending = () => (source ? [...touched].filter(([el]) => source === el || source.contains(el)) : []);

// Changed again in the meantime: stays unsaved.
export function saved(sent) {
  for (const [el, n] of sent) if (touched.get(el) === n) touched.delete(el);
}

export function unsaved() {
  for (const el of touched.keys()) if (!el.isConnected) touched.delete(el);
  return touched.size > 0 || document.querySelector('dialog[open]') !== null;
}
