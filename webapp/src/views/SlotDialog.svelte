<script>
  // One slot of the printer: view or change the assigned spool, or clear the slot.
  import { onMount } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { at } from '../lib/printers.svelte.js';
  import { assignSlot, createBambu, textColor } from '../lib/slots.js';
  import { choicesForSlot } from '../lib/spools.js';
  import Swatches from './Swatches.svelte';

  // slot: identifier of the slot; ondone(message): assigned, cleared or created
  let { slot, name, ondone, onclose } = $props();

  let dlg;
  let ams = $state(null);
  let spools = $state(null);
  let query = $state('');
  let error = $state('');
  let busy = $state(false);

  const tray = $derived(ams ? [...ams.units.flatMap((u) => u.trays), ...ams.external].find((x) => x.slot === slot) : null);
  const slots = $derived(Object.fromEntries((ams?.assigned ?? []).map((a) => [a.spool_id, a.name])));
  const label = (s) => [s.material, s.subtype, s.brand, s.color_name].filter(Boolean).join(' ');
  const place = (s) => (s.location ? s.location + (s.place ? ` · ${s.place}` : '') : '');
  const list = $derived.by(() => {
    if (!tray || !spools) return [];
    const words = query.trim().toLowerCase().split(/\s+/).filter(Boolean);
    return choicesForSlot(spools, tray, slots).filter(({ spool: s }) => {
      const text = `#${s.id} ${label(s)} ${s.location ?? ''} ${s.note ?? ''}`.toLowerCase();
      return words.every((w) => text.includes(w));
    });
  });
  // Heading before the first spool of a different material.
  const firstOther = $derived(list.findIndex((c) => !c.fits && !c.offered));

  async function load() {
    const [a, s] = await Promise.all([api(at('/api/ams'), undefined, { timeout: 5000 }), api('/api/spools')]);
    if (!a.ok || !s.ok) { error = t((a.ok ? s : a).data.error || 'failed'); return; }
    ams = a.data;
    spools = s.data.spools;
  }
  async function run(action) {
    busy = true;
    const msg = await action;
    busy = false;
    if (msg.kind === 'err') error = msg.text;
    else { ondone(msg); dlg.close(); }
  }

  onMount(() => { dlg.showModal(); load(); });
</script>

<dialog bind:this={dlg} onclose={onclose} class="narrow">
  <div class="wrap">
    <div class="dlg-head">
      <h2>{name}</h2>
      <button type="button" class="sec icon" title={t('close')} aria-label={t('close')} onclick={() => dlg.close()}>
        <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" aria-hidden="true"><path d="M4 4l8 8M12 4l-8 8"/></svg>
      </button>
    </div>
    <div class="dlg-body">
      {#if error}<p class="msg err" role="alert">{error}</p>{/if}
      {#if tray && spools}
        <p class="reports">
          {#if tray.loaded}
            {t('slot_reports')} <span class="chip" style="background:{tray.color};color:{textColor(tray.color)}">{tray.material}</span>
          {:else}<span class="hint">{t(tray.present ? 'slot_unset' : 'slot_empty')}</span>{/if}
        </p>
        {#if tray.spool}
          <div class="current">
            <Swatches spool={tray.spool} />
            <div class="what"><b>#{tray.spool.id} {label(tray.spool)}</b>
              <span class="hint">{tray.spool.remaining_g >= 0 ? t('slot_left', { g: tray.spool.remaining_g }) : t('slot_unweighed')}</span></div>
            <a class="btn sec small" href="#spool={tray.spool.id}">{t('edit')}</a>
            <button type="button" class="sec small" disabled={busy} onclick={() => run(assignSlot(slot, 0))}>{t('slot_clear')}</button>
          </div>
          {#if tray.mismatch}<p class="msg err">{t('ams_mismatch', { m: tray.material })}</p>{/if}
        {/if}
        {#if tray.bambu?.offer}
          <div class="callout warn">{t('bambu_found')}: {tray.bambu.series || tray.bambu.material}{tray.bambu.weight_g ? ` · ${tray.bambu.weight_g} g` : ''}
            <button type="button" class="small" disabled={busy} title={t('bambu_create_title')} onclick={() => run(createBambu(slot))}>{t('bambu_create')}</button></div>
        {/if}
        <h3 class="dlg-section">{t(tray.spool ? 'slot_other' : 'slot_choose')}</h3>
        <input type="search" placeholder={t('search')} aria-label={t('search')} bind:value={query}>
        <ul>
          {#each list as c, i (c.spool.id)}
            {#if i === firstOther}<li class="hint sep">{t('slot_other_material')}</li>{/if}
            <li>
              <button type="button" class="pick" disabled={busy} onclick={() => run(assignSlot(slot, c.spool.id))}>
                <Swatches spool={c.spool} />
                <span class="what"><span>#{c.spool.id} {label(c.spool)}</span>
                  {#if c.where || place(c.spool)}<span class="hint">{c.where ? t('in_slot', { s: c.where }) : place(c.spool)}</span>{/if}</span>
                <span class="g">{c.spool.remaining_g >= 0 ? `${c.spool.remaining_g} g` : '–'}</span>
              </button>
            </li>
          {:else}<li class="hint">{t('slot_none_found')}</li>{/each}
        </ul>
      {:else if !error}<p class="hint">{t('working')}</p>{/if}
    </div>
  </div>
</dialog>

<style>
  .wrap { display: flex; flex-direction: column; max-height: 92vh; }
  .reports { margin: 10px 0; }
  .chip { padding: 2px 8px; border-radius: 5px; border: 1px solid var(--line); font-size: 13px; }
  .current { display: flex; align-items: center; flex-wrap: wrap; gap: 8px 10px; padding: 10px; border: 1px solid var(--line); border-radius: 8px; background: var(--bg); }
  .what { display: flex; flex-direction: column; flex: 1; min-width: 140px; text-align: left; overflow-wrap: anywhere; line-height: 1.35; }
  .callout { margin-top: 10px; display: flex; flex-wrap: wrap; gap: 8px; align-items: center; justify-content: space-between; }
  a.btn.sec { background: transparent; color: var(--fg); }
  a.btn.small { padding: 4px 8px; font-size: 13px; }
  .dlg-section { margin: 18px 0 6px; }
  ul { list-style: none; margin: 8px 0 0; padding: 0; display: grid; gap: 4px; }
  .sep { margin: 10px 0 2px; }
  .pick { display: flex; align-items: center; gap: 10px; width: 100%; padding: 8px 10px; background: transparent; color: var(--fg); }
  .pick:hover:not(:disabled) { background: var(--hover); filter: none; }
  .g { font-variant-numeric: tabular-nums; white-space: nowrap; }
</style>
