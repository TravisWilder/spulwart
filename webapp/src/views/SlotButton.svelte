<script>
  // A slot in the printer view: the spool as a ring that shows how full it is, with its color and
  // the weight that is left in the middle.
  // Tap: edit the spool, or assign one if there is none. The small button at the
  // top right puts another spool into the slot; at the top left is the nozzle the slot is loaded in.
  // A spool that lies in an AMS HT without being fed (tray.unfed) keeps the dashed ring of an empty slot.
  import { t } from '../lib/i18n.svelte.js';
  import { textColor } from '../lib/slots.js';
  import { amountOf, isLow, levelOf, shows } from '../lib/tile.js';
  import { views } from '../lib/views.svelte.js';

  let { tray, active = false, nozzles = [], number = false, onclick, onchange } = $props();   // number: show the number of the spool

  const there = $derived(shows(tray));
  const level = $derived(there ? levelOf(tray) : null);
  const amount = $derived(there ? amountOf(tray) : '');
  const inside = $derived(amount.replace('≈ ', '≈'));   // always one line: "742 g", "≈1000 g"
  const low = $derived(there && isLow(tray, views.low));
  const title = $derived([tray.spool_id ? `${t('slot_edit')} (#${tray.spool_id})` : t('slot_choose'), active && t('ams_active'), level === null ? '' : `${level} %`, tray.spool_color].filter(Boolean).join(' · '));
</script>

<div class="slot">
<button type="button" class={['tray', !there && 'empty', active && 'active']} {title} {onclick}>
  <span class="sr">{tray.name}: </span>
  <span class="ring">
    <svg viewBox="0 0 48 48" aria-hidden="true">
      <circle class={['track', !tray.loaded && 'dash']} cx="24" cy="24" r="20" />
      {#if level && !tray.unfed}<circle class={['fill', low && 'low']} cx="24" cy="24" r="20" pathLength="100" stroke-dasharray={`${level} 100`} transform="rotate(-90 24 24)" />{/if}
      {#if there}<circle class="disc" cx="24" cy="24" r="17" fill={tray.color ?? 'var(--line)'} />{#if !inside}<circle class="hub" cx="24" cy="24" r="4" />{/if}{/if}
    </svg>
    {#if inside}<span class={['inside', inside.length > 6 && 'long']} style={tray.color && `color:${textColor(tray.color)}`}>{inside}</span>{/if}
    {#if nozzles.length}<span class="nozzles">{#each nozzles as n (n)}<i title={t('nozzle_side', { side: t('nozzle_' + n) })}>{t(n === 'right' ? 'nozzle_r' : 'nozzle_l')}</i>{/each}</span>{/if}
  </span>
  <span class="mat">{there ? tray.material : t(tray.present ? 'ams_unset' : 'empty')}</span>
  {#if tray.unfed}<span class="sub" title={t('slot_unfed_hint')}>{t('slot_unfed')}</span>
  {:else if tray.spool_id}{#if tray.spool_color}<span class="sub">{tray.spool_color}</span>{/if}
  {:else if tray.loaded || tray.present}<span class="sub link">{t('slot_assign')}</span>{/if}
  {#if number && tray.spool_id}<span class="sub num">#{tray.spool_id}</span>{/if}
</button>
{#if tray.spool_id}<button type="button" class="change" title={t('slot_other')} aria-label={`${tray.name}: ${t('slot_other')}`} onclick={onchange}>
  <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M3 5.5h9.5M10 3l2.5 2.5L10 8M13 10.5H3.5M6 8l-2.5 2.5L6 13" /></svg>
</button>{/if}
</div>

<style>
  .slot { position: relative; display: grid; min-width: 0; }
  /* At the top right of the ring; the area to tap is larger than what is drawn. */
  .change { position: absolute; top: 0; left: calc(50% + 13px); width: 34px; height: 34px; padding: 6px; background: transparent; color: var(--acc); border: 0; }
  .change svg { display: block; box-sizing: border-box; width: 22px; height: 22px; padding: 3px; border-radius: 50%; background: var(--card); box-shadow: 0 0 0 1px var(--line); }
  .change:hover:not(:disabled) { filter: none; }
  .change:hover svg { background: var(--acc); color: var(--card); }
  .tray { display: flex; flex-direction: column; align-items: center; text-align: center; min-width: 0; min-height: 48px; padding: 8px 4px; font-size: 13px; line-height: 1.35; background: transparent; color: var(--fg); border: 1px solid transparent; border-radius: 8px; }
  .tray:hover:not(:disabled) { background: var(--hover); filter: none; }
  .tray.empty { color: var(--dim); }
  .tray.active { border-color: var(--acc); background: color-mix(in srgb, var(--acc) 10%, transparent); }
  .ring { position: relative; width: 66px; height: 66px; margin-bottom: 5px; flex: none; }
  .ring svg { width: 100%; height: 100%; display: block; }
  .track, .fill { fill: none; }
  .track, .fill { stroke-width: 4.5; }
  .track { stroke: var(--line); }
  .dash { stroke-width: 2; stroke-dasharray: 5 5; }
  .fill { stroke: var(--acc); }
  .fill.low { stroke: var(--warn); }
  .disc { stroke: color-mix(in srgb, var(--fg) 30%, transparent); stroke-width: 1; }
  .hub { fill: var(--card); }
  .inside { position: absolute; inset: 0; display: flex; align-items: center; justify-content: center; white-space: nowrap; font-size: 13px; font-weight: 700; letter-spacing: -.02em; font-variant-numeric: tabular-nums; }
  .inside.long { font-size: 11px; }
  .mat { font-weight: 600; }
  .mat, .sub { max-width: 100%; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .empty .mat { font-weight: 400; white-space: normal; }
  .sub { font-size: 12px; color: var(--dim); }
  .link { color: var(--acc); }
  .num { font-variant-numeric: tabular-nums; }
  .nozzles { position: absolute; top: -3px; left: -7px; display: flex; gap: 2px; }
  .nozzles i { font: 700 11px/17px var(--font); width: 17px; height: 17px; border-radius: 50%; background: var(--fg); color: var(--bg); box-shadow: 0 0 0 2px var(--card); }
  .sr { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); }
</style>
