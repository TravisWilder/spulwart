// Assign a spool to a slot: shared by inventory and status.
import { api } from './api.svelte.js';
import { t } from './i18n.svelte.js';

// Result as a finished message { kind: 'ok' | 'warn' | 'err' | '', text }. The device also sets the
// slot at the printer; without write access and with Bambu spools there is nothing to report.
export async function assignSlot(slot, spool) {
  const r = await api('/api/ams/assign', { slot, spool_id: Number(spool) || 0 });
  if (!r.ok) return { kind: 'err', text: t(r.data.error || 'failed') };
  const p = r.data.printer;
  if (['sent', 'same'].includes(p)) return { kind: 'ok', text: t('ams_set_' + p) };
  if (['waiting', 'printing', 'no_profile', 'failed'].includes(p)) return { kind: 'warn', text: t('ams_set_' + p) };
  return { kind: '', text: '' };
}

// A spool that is in a slot was edited: what the device did at the printer (printer from /api/spool/save),
// as a message like the one above.
export function editedInSlot(printer, slot) {
  const text = ['sent', 'waiting', 'printing', 'no_profile', 'failed', 'bambu'].includes(printer) ? t('edit_set_' + printer, { slot }) : '';
  return { kind: !text ? '' : ['no_profile', 'failed'].includes(printer) ? 'err' : 'ok', text };
}

// Create a spool from the tag data of an unknown Bambu spool.
export async function createBambu(slot) {
  const r = await api('/api/bambu/create', { slot });
  return r.ok ? { kind: 'ok', text: t('bambu_created', { id: r.data.id }) } : { kind: 'err', text: t(r.data.error || 'failed') };
}

// Text color on top of the filament color.
export function textColor(hex) {
  const n = parseInt(hex.slice(1), 16);
  return (n >> 16) * 0.299 + ((n >> 8) & 255) * 0.587 + (n & 255) * 0.114 > 140 ? '#000' : '#fff';
}
