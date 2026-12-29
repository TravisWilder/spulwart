// How wide the pages may get: remembered per browser, as it depends on the screen. The sizes are in app.css.
export const WIDTHS = ['normal', 'wide', 'full'];
const saved = () => { try { return localStorage.getItem('width'); } catch { return null; } };
export const width = $state({ mode: WIDTHS.includes(saved()) ? saved() : 'normal' });

const apply = () => { document.documentElement.dataset.width = width.mode; };
apply();

export function setWidth(mode) {
  width.mode = mode;
  try { localStorage.setItem('width', width.mode); } catch { /* private window: applies until it is closed */ }
  apply();
}
