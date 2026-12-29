// Deleting a spool, from the list and from its dialog: asks first and says how many spools a stock has.
// Answers null if the question was declined, otherwise what the device said.
import { api } from './api.svelte.js';
import { t } from './i18n.svelte.js';
import { isStock } from './spools.js';

export async function removeSpool(s) {
  if (!confirm(t(isStock(s) ? 'confirm_delete_stock' : 'confirm_delete', { id: s.id, n: s.count }))) return null;
  return api('/api/spool/delete', { id: s.id });
}
