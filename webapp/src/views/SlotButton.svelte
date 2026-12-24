<script>
  // A slot in the printer view: the spool as a ring that shows how full it is, with its color in the middle.
  import { t } from '../lib/i18n.svelte.js';
  import { amountOf, isLow, levelOf } from '../lib/tile.js';
  import { views } from '../lib/views.svelte.js';

  let { tray, active = false, nozzles = [], onclick } = $props();

  const level = $derived(tray.loaded ? levelOf(tray) : null);
  const amount = $derived(tray.loaded ? amountOf(tray) : '');
  const low = $derived(tray.loaded && isLow(tray, views.low));
  const title = $derived([active ? t('ams_active') : t('slot_open'), level === null ? '' : `${level} %`, tray.spool_color].filter(Boolean).join(' · '));
</script>

<button type="button" class={['tray', !tray.loaded && 'empty', active && 'active']} {title} {onclick}>
  <span class="sr">{tray.name}: </span>
  <span class="ring">
    <svg viewBox="0 0 48 48" aria-hidden="true">
      <circle class={['track', !tray.loaded && 'dash']} cx="24" cy="24" r="20" />
      {#if level}<circle class={['fill', low && 'low']} cx="24" cy="24" r="20" pathLength="100" stroke-dasharray={`${level} 100`} transform="rotate(-90 24 24)" />{/if}
      {#if tray.loaded}<circle class="disc" cx="24" cy="24" r="13.5" fill={tray.color} /><circle class="hub" cx="24" cy="24" r="4" />{/if}
    </svg>
    {#if nozzles.length}<span class="nozzles">{#each nozzles as n (n)}<i title={t('nozzle_side', { side: t('nozzle_' + n) })}>{t(n === 'right' ? 'nozzle_r' : 'nozzle_l')}</i>{/each}</span>{/if}
  </span>
  <span class="mat">{tray.loaded ? tray.material : t(tray.present ? 'ams_unset' : 'empty')}</span>
  {#if tray.spool_id || amount}<span class={['num', low && 'low']}>{[tray.spool_id && `#${tray.spool_id}`, amount].filter(Boolean).join(' · ')}</span>{/if}
  {#if tray.spool_id}{#if tray.spool_color}<span class="sub">{tray.spool_color}</span>{/if}
  {:else if tray.loaded || tray.present}<span class="sub link">{t('slot_assign')}</span>{/if}
</button>

<style>
  .tray { display: flex; flex-direction: column; align-items: center; min-width: 0; padding: 8px 4px; font-size: 13px; line-height: 1.35; background: transparent; color: var(--fg); border: 1px solid transparent; border-radius: 8px; }
  .tray:hover:not(:disabled) { background: var(--hover); filter: none; }
  .tray.empty { color: var(--dim); }
  .tray.active { border-color: var(--acc); background: color-mix(in srgb, var(--acc) 10%, transparent); box-shadow: none; }
  .ring { position: relative; width: 58px; height: 58px; margin-bottom: 5px; flex: none; }
  .ring svg { width: 100%; height: 100%; display: block; }
  .track, .fill { fill: none; }
  .track, .fill { stroke-width: 4.5; }
  .track { stroke: var(--line); }
  .dash { stroke-width: 2; stroke-dasharray: 5 5; }
  .fill { stroke: var(--acc); }
  .fill.low { stroke: var(--warn); }
  .disc { stroke: color-mix(in srgb, var(--fg) 30%, transparent); stroke-width: 1; }
  .hub { fill: var(--card); }
  .mat { font-weight: 600; }
  .mat, .num, .sub { max-width: 100%; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .empty .mat { font-weight: 400; white-space: normal; }
  .num { font-variant-numeric: tabular-nums; color: var(--dim); }
  .num.low { color: var(--warn); }
  .sub { font-size: 12px; color: var(--dim); }
  .link { color: var(--acc); }
  .nozzles { position: absolute; top: -3px; right: -7px; display: flex; gap: 2px; }
  .nozzles i { font: 700 11px/17px system-ui, sans-serif; width: 17px; height: 17px; border-radius: 50%; background: var(--fg); color: var(--bg); box-shadow: 0 0 0 2px var(--card); }
  .sr { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); }
  @media (max-width: 420px) { .num { font-size: 12px; white-space: normal; } }
</style>
