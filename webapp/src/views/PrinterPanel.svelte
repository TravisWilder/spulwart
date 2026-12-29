<script>
  // The printer on the status page: header with plugs, the running print, messages, AMS with their spools, automatic drying.
  import { t, tJob, fmt, ui } from '../lib/i18n.svelte.js';
  import { api } from '../lib/api.svelte.js';
  import { dampness } from '../lib/autodry.js';
  import { fetchSpools } from '../lib/live.svelte.js';
  import { leftText } from '../lib/dry.js';
  import { forgetGone, hide, isHidden, showAgain } from '../lib/hidden.svelte.js';
  import { actionsFor, finishText } from '../lib/jobctl.js';
  import { watchNfc } from '../lib/nfc.svelte.js';
  import { editedInSlot } from '../lib/slots.js';
  import { dryDone, unitName } from '../lib/tile.js';
  import { loadViews } from '../lib/views.svelte.js';
  import { onMount } from 'svelte';
  import AutoDry from './AutoDry.svelte';
  import DryDialog from './DryDialog.svelte';
  import JobControl from './JobControl.svelte';
  import PrinterHead from './PrinterHead.svelte';
  import PrinterSwitch from './PrinterSwitch.svelte';
  import SlotButton from './SlotButton.svelte';
  import SlotDialog from './SlotDialog.svelte';
  import SlotGrid from './SlotGrid.svelte';
  import SpoolDialog from './SpoolDialog.svelte';

  let { s, reload } = $props();   // s: the whole answer of /api/status

  const printer = $derived(s.printer);
  const online = $derived(printer.link === 'online');
  const printing = $derived(actionsFor(printer.job_state).length > 0);
  const finish = $derived(finishText(printer.finish, s.net.time, ui.lang));
  const fmtDur = (min) => (min >= 60 ? `${Math.floor(min / 60)} h ${min % 60} min` : `${min} min`);
  const meta = $derived([
    printer.layer >= 0 && printer.total_layers > 0 && `${t('layer')} ${printer.layer} / ${printer.total_layers}`,
    printer.remaining_min >= 0 && `${t('remaining')} ${fmtDur(printer.remaining_min)}`,
    finish && t('finish_at', { t: finish }),
  ].filter(Boolean).join(' · '));

  // Tap a spool: edit it right here. Assigning is a dialog of its own: tap a slot without a spool, or "change".
  let slot = $state(null);
  let editing = $state(null);   // { spool, spools, slot, name }
  let slotMsg = $state({ kind: '', text: '' });
  function choose(tr) {
    slotMsg = { kind: '', text: '' };
    slot = { id: tr.slot, name: tr.name };
  }
  let opening = false;
  async function edit(tr) {
    if (opening) return;
    opening = true;
    slotMsg = { kind: '', text: '' };
    const r = await fetchSpools();
    opening = false;
    const spool = r.ok ? r.data.spools.find((x) => x.id === tr.spool_id) : null;
    if (spool) editing = { spool, spools: r.data.spools, slot: tr.slot, name: tr.name };
    else slotMsg = { kind: 'err', text: t(r.ok ? 'not_found' : r.data.error || 'failed') };
  }
  function edited({ printer: result }) {
    slotMsg = editedInSlot(result, editing.name);
    editing = null;
    reload();
  }
  function removed() {
    editing = null;
    reload();
  }
  $effect(() => { if (editing) return watchNfc(); });   // the dialog offers the scanned tag
  function slotDone(msg) {
    slotMsg = msg.text ? { ...msg, text: `${slot.name}: ${msg.text}` } : msg;
    reload();
  }

  let dryUnit = $state(null);   // identifier of the AMS whose drying dialog is open

  // Messages only while the printer is connected (otherwise outdated); most severe first.
  const rank = { fatal: 0, serious: 1, common: 2, unknown: 3, info: 4 };
  const id = $derived(printer.id ?? 0);
  const reported = $derived(online ? [...(printer.hms || []).map((h) => h.code), printer.print_error].filter(Boolean) : []);
  const away = $derived(reported.filter((c) => isHidden(id, c)));   // put away with the X
  const hms = $derived(online ? (printer.hms || []).filter((h) => !away.includes(h.code)).sort((a, b) => rank[a.level] - rank[b.level]) : []);
  const hmsErr = $derived(online && !away.includes(printer.print_error) ? printer.print_error : '');
  $effect(() => { if (online) forgetGone(id, reported); });
  // Colors as on the printer: red only for errors, orange for warnings.
  const hmsClass = (l) => (l === 'fatal' ? 'bad' : l === 'serious' ? 'warn' : '');

  const humidity = (u) => (u.humidity_pct !== undefined ? u.humidity_pct + ' %' : u.humidity_level !== undefined ? 'H' + u.humidity_level : '');

  const groups = $derived([
    ...printer.units.map((u) => ({ key: u.id, name: unitName(u.id), trays: u.trays, unit: u })),
    ...(printer.external.length ? [{ key: 'external', name: t('external'), trays: printer.external }] : []),
  ]);

  onMount(loadViews);   // limit for spools that are running out
</script>

{#snippet one(tr)}
  <SlotButton tray={tr} active={tr.slot === printer.active_slot} nozzles={['left', 'right'].filter((n) => printer.loaded?.[n] === tr.slot)}
    onclick={() => (tr.spool_id ? edit(tr) : choose(tr))} onchange={() => choose(tr)} />
{/snippet}

{#snippet head({ unit: u })}
  {#if u}
    {const damp = $derived(dampness(printer, u))}
    <span class="hint">{u.temp_c !== undefined ? fmt(u.temp_c, 1) + ' °C' : ''}{u.temp_c !== undefined && humidity(u) ? ' · ' : ''}<span
      class={['rh', damp?.level]} title={damp ? t('rh_limits', { g: damp.goal, l: damp.limit }) : undefined}>{humidity(u)}</span></span>
    {#if u.dry && online}
      <button type="button" class={['sec', 'small', 'dry', u.dry.left_min && 'on']} title={t('dry_open', { u: unitName(u.id) })} onclick={() => (dryUnit = u.id)}>
        <svg viewBox="0 0 16 16" fill="currentColor" aria-hidden="true"><path d="M8 1.5c2.4 3 4.4 5.5 4.4 8.1a4.4 4.4 0 0 1-8.8 0C3.6 7 5.6 4.5 8 1.5z"/></svg>
        {u.dry.left_min ? t('dry_left', { t: leftText(u.dry.left_min) }) : t('dry')}
      </button>
    {/if}
  {/if}
{/snippet}

{#snippet progress({ unit: u })}
  {const done = $derived(dryDone(u?.dry))}
  {#if done !== null}<span class="meter low dry-bar" title={t('dry_running', { c: u.dry.set_temp, h: u.dry.set_hours })}><span style="width:{done}%"></span></span>{/if}
{/snippet}

<section>
  <PrinterSwitch />
  {#key printer.id}<PrinterHead {printer} {reload} />{/key}
  {#if printing}
    <div class="job">
      <div class="job-line">
        <span class="job-name" data-private>{printer.job_name || tJob(printer.job_state)}</span>
        {#if printer.percent >= 0}<span class="job-pct">{printer.percent} %</span>{/if}
      </div>
      {#if printer.percent >= 0}<span class="meter"><span style="width:{Math.min(100, printer.percent)}%"></span></span>{/if}
      <div class="job-foot">
        <span class="hint job-meta">{meta}</span>
        {#key printer.id}<JobControl {printer} {reload} />{/key}
      </div>
    </div>
  {/if}
  {#if hms.length || hmsErr}
    <div class={['callout', 'hms', hms.length ? hmsClass(hms[0].level) : 'warn']} role="status">
      <b>{t('hms_title')}</b> <span class="hint">· {t('hms_describe_hint')}</span>
      <button type="button" class="sec icon away" title={t('hms_hide')} aria-label={t('hms_hide')} onclick={() => hide(id, reported)}>
        <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" aria-hidden="true"><path d="M4 4l8 8M12 4l-8 8"/></svg>
      </button>
      <ul>
        {#each hms as h (h.code)}
          <li>
            <span class={['badge', hmsClass(h.level)]}>{t('hms_' + h.level)}</span>
            <span class="what">
              <a class="mono" href={h.url} target="_blank" rel="noopener noreferrer" title={t('hms_describe_title')}>{h.code} ↗</a>
              {#if h.where}<span class="hint">{h.where}</span>{/if}
            </span>
          </li>
        {/each}
        {#if hmsErr}<li class="err">{t('print_error')} <span class="mono">{hmsErr}</span></li>{/if}
      </ul>
    </div>
  {/if}
  {#if printer.short?.length}
    <div class={['callout', 'hms', printer.short.some((x) => !x.refill) && 'warn']} role="status">
      <b>{t('short_title')}</b>
      {#each printer.short as x (x.spool)}
        <div>{t(x.refill ? 'short_refill' : 'short_line', { id: x.spool, w: x.where, g: x.missing_g, r: x.reserve_g })}
          {#if !x.refill}{#if x.reserve_g > 0}{t('short_reserve', { r: x.reserve_g })}{' '}{/if}{t('short_hint')}{/if}</div>
      {/each}
    </div>
  {/if}
  <SlotGrid {groups} slot={one} {head} below={progress} />
  {#if slotMsg.text}<p class={['msg', slotMsg.kind]} role="status">{slotMsg.text}</p>{/if}
  {#key printer.id}<AutoDry {printer} {unitName} {reload} />{/key}
  <details>
    <summary>{t('tech_details')}</summary>
    <dl>
      {#if away.length}<dt>{t('hms_hidden')}</dt><dd>{away.join(', ')} <button type="button" class="small sec" onclick={() => showAgain(id)}>{t('hms_show')}</button></dd>{/if}
      <dt>{t('reports')}</dt><dd>{printer.reports}</dd>
      <dt>{t('link_stats')}</dt><dd>{printer.connects} / {printer.disconnects} / {printer.heartbeat_acks}</dd>
      {#if printer.last_error}<dt>{t('last_error')}</dt><dd data-private>{printer.last_error}</dd>{/if}
    </dl>
  </details>
</section>
{#if slot}{#key slot.id}<SlotDialog slot={slot.id} name={slot.name} ondone={slotDone} onclose={() => (slot = null)} />{/key}{/if}
{#if editing}<SpoolDialog spool={editing.spool} spools={editing.spools} slot={editing.slot} slotName={editing.name} onsaved={edited} ondeleted={removed} onclose={() => (editing = null)} />{/if}
{#if dryUnit !== null}
  {#key dryUnit}<DryDialog {printer} unit={printer.units.find((u) => u.id === dryUnit)} name={unitName(dryUnit)} {reload} onclose={() => (dryUnit = null)} />{/key}
{/if}

<style>
  .hms { margin-top: 12px; position: relative; }
  .hms:has(> .away) { padding-right: 44px; }
  .away { position: absolute; top: 5px; right: 6px; background: transparent; border-color: transparent; }
  .hms ul { list-style: none; margin: 6px 0 0; padding: 0; display: grid; grid-template-columns: auto 1fr; gap: 4px 10px; align-items: baseline; }
  .hms li { display: contents; }
  .hms li.err { display: block; grid-column: 1 / -1; }
  .hms .badge { justify-self: start; }
  .hms .what { display: flex; gap: 8px; align-items: baseline; flex-wrap: wrap; }
  .hms a { white-space: nowrap; text-underline-offset: 3px; }
  .mono { font-family: ui-monospace, SFMono-Regular, Menlo, monospace; font-variant-numeric: tabular-nums; }
  .job { border: 1px solid var(--line); border-radius: 8px; padding: 10px 12px; margin-top: 12px; background: var(--tint); }
  .job-line { display: flex; gap: 8px; align-items: baseline; flex-wrap: wrap; }
  .job-name { flex: 1; min-width: 0; overflow-wrap: anywhere; font-weight: 600; }
  .job-pct { font-variant-numeric: tabular-nums; font-weight: 600; }
  .job .meter { height: 6px; margin: 6px 0 4px; }
  .job-foot { display: flex; gap: 6px 16px; align-items: center; justify-content: space-between; flex-wrap: wrap; }
  .job-meta { font-variant-numeric: tabular-nums; }
  .rh.warn { color: var(--warn); }
  .rh.bad { color: var(--bad); font-weight: 600; }
  .dry { margin-left: auto; display: inline-flex; align-items: center; gap: 5px; white-space: nowrap; font-variant-numeric: tabular-nums; }
  .dry svg { width: 12px; height: 12px; color: var(--acc); }
  .dry.on, .dry.on svg { color: var(--warn); }
  .dry-bar { margin: 6px 0 2px; }
  details { margin-top: 12px; font-size: 13px; }
  summary { color: var(--dim); cursor: pointer; width: fit-content; }
  summary:hover { color: var(--fg); }
  summary:focus-visible { outline: 2px solid var(--acc); outline-offset: 2px; border-radius: 3px; }
  dl { display: grid; grid-template-columns: max-content 1fr; gap: 4px 20px; margin: 8px 0 0; }
  dt { color: var(--dim); }
  dd { margin: 0; font-variant-numeric: tabular-nums; overflow-wrap: anywhere; }
</style>
