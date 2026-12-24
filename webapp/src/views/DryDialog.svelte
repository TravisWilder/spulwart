<script>
  // Dry filament in an AMS (AMS 2 Pro, AMS HT): choose temperature and duration, start,
  // or stop the drying in progress. Whether it runs is shown by the remaining time in the status.
  import { onMount } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { clampChoice, leftText } from '../lib/dry.js';
  import { t } from '../lib/i18n.svelte.js';
  import { replyState } from '../lib/jobctl.js';
  import HumidityChart from './HumidityChart.svelte';
  import { withPrinter } from '../lib/printers.js';

  // unit: entry from printer.units (follows the status), undefined = no longer there
  let { printer, unit, name, reload, onclose } = $props();

  let dlg;
  let temp = $state(0);
  let hours = $state(0);
  let busy = $state(false);
  let error = $state('');
  let waiting = $state(null);   // { base, until, start }
  let now = $state(Date.now());

  const dry = $derived(unit?.dry);
  const running = $derived(!!dry?.left_min);
  const online = $derived(printer.link === 'online');
  const pick = $derived(dry?.max_temp ? clampChoice(dry, temp, hours) : null);
  const reply = $derived(waiting ? replyState(waiting, printer, now) : '');

  $effect(() => { void printer; now = Date.now(); });
  // Once drying starts or ends, the last feedback is outdated.
  $effect(() => { void running; waiting = null; error = ''; });

  async function send(start) {
    busy = true;
    error = '';
    waiting = null;
    const base = printer.cmd_seq ?? 0;
    const r = await api(withPrinter('/api/printer/drying', printer.id ?? 0), { unit: unit.id, ...(start ? pick : { stop: true }) });
    busy = false;
    if (!r.ok) {
      const own = { offline: 'slicer_offline', no_signing: 'ctl_no_signing' };
      error = t(own[r.data.error] ?? r.data.error ?? 'failed');
      return;
    }
    waiting = { base, until: Date.now() + 15000, start };
    reload?.();
  }

  onMount(() => dlg.showModal());
</script>

<dialog bind:this={dlg} onclose={onclose} class="narrow">
  <div class="dlg-head">
    <h2>{t('dry_title', { u: name })}</h2>
    <button type="button" class="sec icon" title={t('close')} aria-label={t('close')} onclick={() => dlg.close()}>
      <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" aria-hidden="true"><path d="M4 4l8 8M12 4l-8 8"/></svg>
    </button>
  </div>
  <div class="dlg-body">
    {#if running}
      <p class="left">{t('dry_left', { t: leftText(dry.left_min) })}</p>
      {#if dry.set_temp && dry.set_hours}<p class="hint">{t('dry_set', { c: dry.set_temp, h: dry.set_hours })}</p>{/if}
    {:else if pick}
      <div class="pair">
        <label>{t('dry_temp')}: <b>{pick.temp} °C</b>
          <input type="range" min={dry.min_temp} max={dry.max_temp} step="5" value={pick.temp} oninput={(e) => (temp = +e.target.value)}></label>
        <label>{t('dry_hours')}: <b>{pick.hours} h</b>
          <input type="range" min="1" max="24" step="1" value={pick.hours} oninput={(e) => (hours = +e.target.value)}></label>
      </div>
      {#if dry.limit_slot}
        <p class="hint">{dry.limit_material ? t('dry_limit', { c: dry.max_temp, s: dry.limit_slot, m: dry.limit_material }) : t('dry_limit_unknown', { c: dry.max_temp, s: dry.limit_slot })}</p>
      {/if}
      {#if dry.why}<p class="callout warn">{t(`dry_why_${dry.why}`)}</p>{/if}
    {:else}
      <p class="hint">{t('dry_no_unit')}</p>
    {/if}
    {#if unit}<HumidityChart printer={printer.id ?? 0} unit={unit.id} goal={unit.auto?.goal ?? 0} />{/if}
    <p role="status" class="reply">
      {#if error}<span class="msg err">{error}</span>
      {:else if reply === 'waiting'}<span class="hint">{t('ctl_sending')}</span>
      {:else if reply === 'ok'}<span class="msg ok">{t(waiting.start ? 'dry_accepted' : 'ctl_accepted')}</span>
      {:else if reply === 'none'}<span class="msg err">{t('slicer_noreply')}</span>
      {:else if reply === 'failed'}<span class="msg err">{t('ctl_rejected', { m: printer.last_cmd_result })}</span>{/if}
    </p>
    {#if printer.control === 'locked'}
      <p class="hint">{t('ctl_locked')} <a href="#settings/general/web">{t('ctl_unlock')}</a></p>
    {:else if printer.control === 'no_signing'}
      <p class="hint">{t('ctl_no_signing')} <a href="#settings/printer/all">{t('ctl_setup')}</a></p>
    {/if}
  </div>
  <div class="dlg-foot">
    {#if running}
      <button type="button" class="danger" disabled={busy || !online || printer.control !== 'ok' || reply === 'waiting'} onclick={() => send(false)}>{t('dry_stop')}</button>
    {:else if pick}
      <button type="button" disabled={busy || !online || printer.control !== 'ok' || reply === 'waiting'} onclick={() => send(true)}>{t('dry_start')}</button>
    {/if}
    <button type="button" class="sec" onclick={() => dlg.close()}>{t('close')}</button>
  </div>
</dialog>

<style>
  .left { font-size: 22px; font-variant-numeric: tabular-nums; margin: 8px 0 2px; color: var(--warn); }
  .pair { display: grid; grid-template-columns: repeat(auto-fit, minmax(180px, 1fr)); gap: 14px 24px; margin: 8px 0; }
  .pair label { display: grid; gap: 6px; font-variant-numeric: tabular-nums; }
  .pair input { width: 100%; }
  .reply { min-height: 1.4em; margin: 10px 0 0; }
  .reply .msg { margin: 0; }
</style>
