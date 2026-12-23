// Dark, light or like the system: remembered per browser. The colours are in app.css.
export const THEMES = ['dark', 'light', 'system'];
const saved = () => { try { return localStorage.getItem('theme'); } catch { return null; } };
export const theme = $state({ mode: THEMES.includes(saved()) ? saved() : 'dark' });

const system = matchMedia('(prefers-color-scheme: light)');
function apply() {
  const light = theme.mode === 'light' || (theme.mode === 'system' && system.matches);
  document.documentElement.dataset.theme = light ? 'light' : 'dark';
  document.querySelector('meta[name=theme-color]')?.setAttribute('content', light ? '#ffffff' : '#1a2027');
}
apply();
system.addEventListener('change', apply);

export function nextTheme() {
  theme.mode = THEMES[(THEMES.indexOf(theme.mode) + 1) % THEMES.length];
  try { localStorage.setItem('theme', theme.mode); } catch { /* private window: applies until it is closed */ }
  apply();
}
