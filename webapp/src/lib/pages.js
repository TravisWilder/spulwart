// Pages of a long list (tests/pages.test.mjs).
export const SIZES = [20, 50, 100, 0];   // 0 = all

// Part of the list for a page (from 1). A page that no longer exists, for example after a filter, becomes the last one.
export function pageOf(list, page, size) {
  const pages = size > 0 ? Math.max(1, Math.ceil(list.length / size)) : 1;
  const p = Math.min(Math.max(1, page), pages);
  const from = size > 0 ? (p - 1) * size : 0;
  const rows = size > 0 ? list.slice(from, from + size) : list;
  return { rows, page: p, pages, first: rows.length ? from + 1 : 0, last: from + rows.length };
}
