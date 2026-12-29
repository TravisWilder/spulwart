<script>
  // Edits a spool on the page that shows its number, instead of jumping to the inventory. The numbers stay links
  // (#spool=17), so they can still be opened in another tab:  <a href=… onclick={(e) => editor.open(e, s)}>
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { watchNfc } from '../lib/nfc.svelte.js';
  import { editedInSlot } from '../lib/slots.js';
  import SpoolDialog from './SpoolDialog.svelte';

  let { spools, onchanged, onmsg } = $props();   // onmsg: { kind, text }, text '' = nothing to say

  let editing = $state(null);   // { spool, slot, name }
  let opening = false;

  export async function open(e, spool) {
    if (e.ctrlKey || e.metaKey || e.shiftKey || e.altKey) return;
    e.preventDefault();
    if (opening) return;
    opening = true;
    const r = await api('/api/ams');
    opening = false;
    if (!r.ok) { onmsg({ kind: 'err', text: t(r.data.error || 'failed') }); return; }
    const at = r.data.assigned?.find((a) => a.spool_id === spool.id);
    onmsg({ kind: '', text: '' });
    editing = { spool, slot: at?.slot ?? null, name: at?.name ?? '' };
  }
  function saved({ printer }) {
    onmsg(editedInSlot(printer, editing.name));
    editing = null;
    onchanged();
  }
  function removed() {
    editing = null;
    onchanged();
  }
  $effect(() => { if (editing) return watchNfc(); });   // the dialog offers the scanned tag
</script>

{#if editing}<SpoolDialog spool={editing.spool} {spools} slot={editing.slot} slotName={editing.name} onsaved={saved} ondeleted={removed} onclose={() => (editing = null)} />{/if}
