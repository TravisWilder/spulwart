<script>
  // Slots of the printer with the assigned spool. Assign through a drop-down list.
  // Unknown Bambu spools (the AMS reads their tag): create one or pick a matching one.
  import { api, poll } from '../lib/api.svelte.js';
  import { fmt, t } from '../lib/i18n.svelte.js';

  import { isStock } from '../lib/spools.js';
  import { assignSlot, createBambu, textColor } from '../lib/slots.js';
  import { at, printers, setList, several } from '../lib/printers.svelte.js';
  import PrinterSwitch from './PrinterSwitch.svelte';

  let { spools, onslots, onchanged } = $props();

  let ams = $state(null);
  let msg = $state({ kind: '', text: '' });

  async function load() {
    const r = await api(at('/api/ams'), undefined, { timeout: 5000 });
    if (!r.ok) return;
    setList(r.data.printers);
    if (!ams || (r.data.printer ?? 0) === printers.id) ams = r.data;   // discard a reply for the previously selected printer
    // Spool -> slot name, for the marker in the table
    onslots?.(Object.fromEntries(r.data.assigned.map((a) => [a.spool_id, a.name])), Object.fromEntries(r.data.assigned.map((a) => [a.spool_id, a.slot])));
  }

  async function run(action) {
    msg = await action;
    await load();
    onchanged?.();   // the spool may have received the Bambu identifier in the process
  }

  const choices = $derived(spools.filter((s) => !s.archived && !isStock(s)).sort((a, b) => a.id - b.id));
  const byId = $derived(Object.fromEntries(spools.map((s) => [s.id, s])));
  const suggested = (tr) => (tr.bambu?.offer ? tr.bambu.candidates.filter((id) => byId[id]) : []);
  const others = (tr) => { const c = suggested(tr); return c.length ? choices.filter((s) => !c.includes(s.id)) : choices; };
  const label = (s) => `#${s.id} ${s.material} ${s.brand} ${s.color_name}`.trim();
  const groups = $derived(ams ? [
    ...ams.units.map((u) => ({ title: u.name, trays: u.trays })),
    ...(ams.external.length ? [{ title: t('external'), trays: ams.external }] : []),
  ] : []);

  $effect(() => { void printers.id; return poll(load, 5000); });
</script>

{#if ams && (groups.length || several())}
  <section>
    <h2>{t('ams_title')}</h2>
    <PrinterSwitch />
    <div class="hint">{t('ams_hint')}</div>
    {#if msg.text}<div class={['msg', msg.kind]}>{msg.text}</div>{/if}
    {#if ams.staged}
      <div class="msg ok">{ams.staged.name
        ? t('ams_staged_in', { id: ams.staged.spool_id, s: ams.staged.name })
        : t('ams_staged', { id: ams.staged.spool_id })}</div>
    {/if}
    {#if !groups.length}<p class="hint">{t('ams_no_report')}</p>{/if}
    <div class="ams-grid">
      {#each groups as g (g.title)}
        <div>
          <h3>{g.title}</h3>
          <div class="ams-slots">
            {#each g.trays as tr (tr.slot)}
              <div class="ams-slot">
                <div class={['tray', tr.bambu?.offer && 'offer', tr.active && 'active']} title={tr.active ? t('ams_active') : undefined} style={tr.loaded ? `background:${tr.color};color:${textColor(tr.color)}` : ''}>
                  {tr.loaded ? `${tr.material}${tr.remain_pct >= 0 ? ` ${tr.remain_pct}%` : ''}` : t(tr.present ? 'ams_unset' : tr.unfed ? 'slot_unfed' : 'empty')}
                </div>
                <select value={tr.spool?.id ?? 0} onchange={(e) => run(assignSlot(tr.slot, e.currentTarget.value))}>
                  <option value={0}>–</option>
                  {#if suggested(tr).length}
                    <optgroup label={t('bambu_suggest')}>
                      {#each suggested(tr) as id (id)}<option value={id}>{label(byId[id])}</option>{/each}
                    </optgroup>
                    <optgroup label={t('bambu_all')}>
                      {#each others(tr) as s (s.id)}<option value={s.id}>{label(s)}</option>{/each}
                    </optgroup>
                  {:else}
                    {#each choices as s (s.id)}<option value={s.id}>{label(s)}</option>{/each}
                  {/if}
                </select>
                {#if tr.spool}
                  <div class="hint">{tr.spool.remaining_g >= 0 ? `${tr.spool.remaining_g} g` : ''}</div>
                  {#if tr.k?.state === 'ok' || (tr.k?.name && (!tr.k.state || tr.k.state === 'none'))}<div class="hint">{t('k_value', { k: fmt(tr.k.value, 3), n: tr.k.name })}</div>
                  {:else if tr.k?.state && tr.k.state !== 'none'}<div class={['hint', tr.k.state !== 'pending' && 'warn']}>{t('k_state_' + tr.k.state)}</div>{/if}
                  {#if tr.mismatch}<div class="msg err">{t('ams_mismatch', { m: tr.material })}</div>{/if}
                  {#if tr.bambu && !tr.bambu.offer && tr.bambu.spool_id === tr.spool.id}<div class="hint ok">{t('bambu_linked')}</div>{/if}
                {/if}
                {#if tr.bambu?.offer}
                  <div class="bambu-offer">
                    <span class="hint warn">{t('bambu_found')}: {tr.bambu.series || tr.bambu.material}{tr.bambu.weight_g ? ` · ${tr.bambu.weight_g} g` : ''}</span>
                    <button type="button" class="small" title={t('bambu_create_title')} onclick={() => run(createBambu(tr.slot))}>{t('bambu_create')}</button>
                  </div>
                {/if}
              </div>
            {/each}
          </div>
        </div>
      {/each}
    </div>
  </section>
{/if}

<style>
  .tray.offer { outline: 2px solid var(--warn); outline-offset: 1px; }
  .bambu-offer { display: flex; flex-direction: column; gap: 3px; }
  .bambu-offer .hint { font-size: 12px; line-height: 1.3; }
  .hint.warn { color: var(--warn); }
  .hint.ok { color: var(--ok); }
</style>
