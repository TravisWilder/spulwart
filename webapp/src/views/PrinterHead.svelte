<script>
  // Header of the printer view: state, temperatures and the smart plugs (the printer's and those of its AMS,
  // printer.ht_plugs) with small buttons. The device decides whether switching off is allowed.
  import { api } from '../lib/api.svelte.js';
  import { t, tJob, tLink, fmt } from '../lib/i18n.svelte.js';
  import { actionsFor } from '../lib/jobctl.js';
  import { afterNote, offQuestions, plugActions } from '../lib/plug.js';
  import { tempsOf, unitName } from '../lib/tile.js';

  let { printer, reload } = $props();

  let busy = $state(false);
  let error = $state('');

  const online = $derived(printer.link === 'online');
  const printing = $derived(actionsFor(printer.job_state).length > 0);
  // A finished print keeps its name; while printing it is in the box below.
  const last = $derived(online && printer.job_state === 'FINISH' ? printer.job_name : '');
  const plugs = $derived([
    ...(printer.ht_plugs ?? []).map((p) => ({ p, ht: true, name: (p.units ?? [p.unit]).map(unitName).join(' + ') })),
    ...(printer.plug ? [{ p: printer.plug, ht: false, name: '' }] : []),
  ].map((x) => ({ ...x, actions: plugActions(x.p), note: noteOf(x.p) })));
  const locked = $derived(plugs.some((x) => !x.p.control && x.actions.length));

  function textOf(plug) {
    if (plug.busy) return t('plug_busy');
    if (!plug.known) return plug.error ? t(plug.error) : t('plug_asking');
    if (!plug.on) return t('plug_off');
    return plug.watts === undefined ? t('plug_on') : `${t('plug_on')} · ${fmt(plug.watts, plug.watts < 10 ? 1 : 0)} W`;
  }
  function noteOf(plug) {
    if (!plug.known) return '';
    if (plug.fault) return t('plug_fault');
    if (plug.error) return t(plug.error);
    if (afterNote(plug)) return t(afterNote(plug));
    if (plug.on && plug.block === 'hot') return t('plug_block_hot', { c: printer.nozzle_c ?? '?' });
    return plug.on && ['drying', 'updating', 'unknown'].includes(plug.block) ? t(`plug_block_${plug.block}`) : '';
  }

  async function send({ p, ht, name }, action) {
    const ask = ht ? t('plug_ask_ht', { u: name }) : offQuestions(printer).map((k) => t(k)).join('\n\n');
    if (action === 'off' && !confirm(ask)) return;
    const id = printer.id ?? 0;
    busy = true;
    error = '';
    const r = ['on', 'off'].includes(action)
      ? await api('/api/plug/switch', { printer: id, ...(ht ? { unit: p.unit } : {}), on: action === 'on', ...(action === 'off' ? { confirm: true } : {}) })
      : await api('/api/plug/after', { printer: id, on: action !== 'keep' });
    busy = false;
    if (!r.ok) error = t(r.data.error || 'failed', { c: printer.nozzle_c ?? '?' });
    reload?.();
  }
</script>

{#snippet button(x, a)}
  {const full = $derived(t(`plug_do_${a}${x.ht ? '_ht' : ''}`, { u: x.name }))}
  {const short = $derived(!x.ht && ['on', 'off'].includes(a) ? t(`plug_short_${a}`) : full)}
  <button type="button" class={['small', (x.ht || a !== 'on') && 'sec', a === 'off' && 'danger-hover']} disabled={busy} title={full} aria-label={full} onclick={() => send(x, a)}>{short}</button>
{/snippet}

<div class="head">
  <span class={['lamp', online ? 'ok' : printer.link === 'connecting' ? '' : 'bad', online && printing && 'run']}></span>
  <h2>{printer.name || t('printer')}</h2>
  <span class="state">{online && printer.job_state ? tJob(printer.job_state) : tLink(printer.link)}{#if last}: <span data-private>{last}</span>{/if}</span>
  <div class="do">
    {#each plugs as x (x.p.unit ?? 'printer')}
      {#if x.p.control}{#each x.actions as a (a)}{@render button(x, a)}{/each}{/if}
    {/each}
  </div>
</div>
<div class="facts">
  {#if online}
    {#each tempsOf(printer.temps, printer.targets) as [key, c, target] (key)}<span class="fact">{t('temp_' + key)} <b>{c}{target ? '' : '°'}</b>{target ? ` / ${target}°` : ''}</span>{/each}
  {/if}
  {#each plugs.toReversed() as { p, name } (p.unit ?? 'printer')}
    <span class={['fact', !p.known && p.error || p.fault ? 'bad' : '']}>
      <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M5.5 1.8v3M10.5 1.8v3M3.8 4.8h8.4v2.4a4.2 4.2 0 0 1-8.4 0zM8 11.4v2.8" /></svg>
      <span class="sr">{t('plug_socket')}{name ? ' ' : ': '}</span>{name ? `${name}: ` : ''}<b>{textOf(p)}</b>
    </span>
  {/each}
  {#if !online && printer.last_error}<span class="fact" data-private>{printer.last_error}</span>{/if}
</div>
<div class="notes" role="status">
  {#if error}<p class="msg err">{error}</p>{/if}
  {#each plugs.filter((x) => x.note) as x (x.p.unit ?? 'printer')}<p class="hint">{x.name ? `${x.name}: ` : ''}{x.note}</p>{/each}
  {#if locked}<p class="hint">{t('ctl_locked')} <a href="#settings/general/web">{t('ctl_unlock')}</a></p>{/if}
</div>

<style>
  .head { display: flex; align-items: center; gap: 6px 10px; flex-wrap: wrap; }
  .head h2 { margin: 0; }
  .lamp { --c: var(--dim); flex: none; width: 10px; height: 10px; border-radius: 50%; background: var(--c); box-shadow: 0 0 0 3px color-mix(in srgb, var(--c) 22%, transparent); margin-left: 3px; }
  .lamp.ok { --c: var(--ok); }
  .lamp.bad { --c: var(--bad); }
  .lamp.run { --c: var(--acc); }
  .state { color: var(--dim); min-width: 0; overflow-wrap: anywhere; }
  .do { margin-left: auto; display: flex; gap: 6px; flex-wrap: wrap; }
  .do .danger-hover:hover:not(:disabled) { color: var(--bad); border-color: var(--bad); }
  .facts { display: flex; flex-wrap: wrap; gap: 4px 16px; margin: 10px 0 0; font-size: 13px; color: var(--dim); font-variant-numeric: tabular-nums; }
  .fact { white-space: nowrap; }
  .fact b { font-weight: 600; color: var(--fg); }
  .fact.bad b { color: var(--bad); }
  .fact svg { width: 13px; height: 13px; vertical-align: -2px; }
  .notes p { margin: 6px 0 0; }
  .sr { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); }
</style>
