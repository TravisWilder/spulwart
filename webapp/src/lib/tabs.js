// Narrow screen: scroll a bar of tabs so that the selected one is visible.
export function showCurrent(bar) {
  const a = bar?.querySelector('[aria-current]');
  if (a) bar.scrollLeft = a.offsetLeft - bar.offsetLeft - (bar.clientWidth - a.offsetWidth) / 2;
}
