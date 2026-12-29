<script>
  // The slots of the printer with their spools, drawn as on the status page, plus the number of each spool:
  // tap a spool to edit it, the arrows (or an empty slot) to assign another one. Below a slot is what needs
  // attention: K value, wrong material, an unknown Bambu spool (the AMS reads its tag).
  import { api, poll } from '../lib/api.svelte.js';
  import { fmt, t } from '../lib/i18n.svelte.js';
  import { createBambu } from '../lib/slots.js';
  import { tileOf } from '../lib/tile.js';
  import { at, printers, setList, several } from '../lib/printers.svelte.js';
  import PrinterSwitch from './PrinterSwitch.svelte';
  import SlotButton from './SlotButton.svelte';
  import SlotDialog from './SlotDialog.svelte';
  import SlotGrid from './SlotGrid.svelte';

  let { spools, onslots, onchanged, onedit } = $props();

  let ams = $state(null);
  let msg = $state({ kind: '', text: '' });
  let slot = $state(null);   // slot in the dialog

  async function load() {
    const r = await api(at('/api/ams'), undefined, { timeout: 5000 });
    if (!r.ok) return;
    setList(r.data.printers);
    if (!ams || (r.data.printer ?? 0) === printers.id) ams = r.data;   // discard a reply for the previously selected printer
    // Spool -> slot name, for the marker in the table
    onslots?.(Object.fromEntries(r.data.assigned.map((a) => [a.spool_id, a.name])), Object.fromEntries(r.data.assigned.map((a) => [a.spool_id, a.slot])));
  }

  async function done(m, name) {
    msg = m.text ? { ...m, text: `${name}: ${m.text}` } : m;
    await load();
    onchanged?.();   // the spool may have received the Bambu identifier in the process
  }

  const byId = $derived(Object.fromEntries(spools.map((s) => [s.id, s])));
  const spoolIn = (tr) => (tr.spool ? byId[tr.spool.id] ?? tr.spool : null);   // the list is more up to date after an edit
  const groups = $derived(ams ? [
    ...ams.units.map((u) => ({ key: u.name, name: u.name, trays: u.trays })),
    ...(ams.external.length ? [{ key: 'external', name: t('external'), trays: ams.external }] : []),
  ] : []);
  const choose = (tr) => { msg = { kind: '', text: '' }; slot = { id: tr.slot, name: tr.name }; };

  $effect(() => { void printers.id; return poll(load, 5000); });
</script>

{#snippet one(tr)}
  <div class="cell">
    <SlotButton tray={tileOf(tr, spoolIn(tr))} active={!!tr.active} number
      onclick={() => (tr.spool ? onedit(spoolIn(tr)) : choose(tr))} onchange={() => choose(tr)} />
    {#if tr.spool}
      {#if tr.mismatch}<div class="note bad">{t('ams_mismatch', { m: tr.material })}</div>{/if}
      {#if tr.k?.state === 'ok' || (tr.k?.name && (!tr.k.state || tr.k.state === 'none'))}<div class="note" title={tr.k.name}>{t('k_short', { k: fmt(tr.k.value, 3) })}</div>
      {:else if tr.k?.state && tr.k.state !== 'none'}<div class={['note', tr.k.state !== 'pending' && 'warn']}>{t('k_state_' + tr.k.state)}</div>{/if}
      {#if tr.bambu && !tr.bambu.offer && tr.bambu.spool_id === tr.spool.id}<div class="note ok">{t('bambu_linked')}</div>{/if}
    {/if}
    {#if tr.bambu?.offer}
      <div class="note warn">{t('bambu_found')}: {tr.bambu.series || tr.bambu.material}{tr.bambu.weight_g ? ` · ${tr.bambu.weight_g} g` : ''}</div>
      <button type="button" class="small" title={t('bambu_create_title')} onclick={async () => done(await createBambu(tr.slot), tr.name)}>{t('bambu_create')}</button>
    {/if}
  </div>
{/snippet}

{#if ams && (groups.length || several())}
  <section class="in-printer">
    <h2>{t('ams_title')}</h2>
    <PrinterSwitch />
    <div class="hint">{t('ams_hint')}</div>
    {#if msg.text}<div class={['msg', msg.kind]} role="status">{msg.text}</div>{/if}
    {#if ams.staged}
      <div class="msg ok">{ams.staged.name
        ? t('ams_staged_in', { id: ams.staged.spool_id, s: ams.staged.name })
        : t('ams_staged', { id: ams.staged.spool_id })}</div>
    {/if}
    {#if groups.length}<SlotGrid {groups} slot={one} />{:else}<p class="hint">{t('ams_no_report')}</p>{/if}
  </section>
{/if}
{#if slot}{#key slot.id}<SlotDialog slot={slot.id} name={slot.name} ondone={(m) => done(m, slot.name)} onclose={() => (slot = null)} />{/key}{/if}

<style>
  .cell { display: flex; flex-direction: column; gap: 3px; min-width: 0; }
  .note { font-size: 12px; line-height: 1.3; text-align: center; color: var(--dim); overflow-wrap: anywhere; }
  .note.warn { color: var(--warn); }
  .note.ok { color: var(--ok); }
  .note.bad { color: var(--bad); }
</style>
