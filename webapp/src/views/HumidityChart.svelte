<script>
  // Humidity of an AMS over the last seven days: line, target, periods of heating. Pointer or
  // arrow keys show the single value.
  import { onMount } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { humidityChart, nearest } from '../lib/autodry.js';
  import { t, ui } from '../lib/i18n.svelte.js';
  import { withPrinter } from '../lib/printers.js';

  let { printer, unit, goal = 0 } = $props();

  let data = $state(null);
  let width = $state(0);
  let at = $state(-1);

  const box = $derived({ w: Math.max(width, 120), h: 132, left: 30, top: 8, bottom: 18 });
  const c = $derived(data ? humidityChart(data, box, goal) : null);
  const day = (ms) => new Date(ms).toLocaleDateString(ui.lang, { weekday: 'short' });
  const when = (ms) => new Date(ms).toLocaleString(ui.lang, { weekday: 'short', hour: '2-digit', minute: '2-digit' });
  const read = (i) => (data.rh[i] === null ? '–' : `${data.rh[i]} %`) + (data.heating[i] ? ` · ${t('auto_chart_heat')}` : '');
  const last = $derived(c ? read(c.n - 1) : '');

  function key(e) {
    const by = { ArrowLeft: -1, ArrowRight: 1 }[e.key];
    if (!by || !c) return;
    e.preventDefault();
    at = Math.min(c.n - 1, Math.max(0, (at < 0 ? c.n - 1 : at) + by));
  }

  onMount(async () => {
    const r = await api(withPrinter(`/api/drying/history?unit=${unit}`, printer), undefined, { timeout: 5000 });
    data = r.ok ? r.data : { rh: [] };
  });
</script>

<figure>
  <figcaption>
    <span>{t('auto_chart')}</span>
    {#if c}<output>{at >= 0 ? `${when(c.time(at))}: ${read(at)}` : ''}</output>{/if}
  </figcaption>
  <div bind:clientWidth={width}>
    {#if c}
      <!-- svelte-ignore a11y_no_noninteractive_tabindex, a11y_no_noninteractive_element_interactions -->
      <svg width={box.w} height={box.h} role="img" tabindex="0" aria-label="{t('auto_chart')}: {last}"
        onpointermove={(e) => (at = nearest(c, box, e.offsetX))} onpointerdown={(e) => (at = nearest(c, box, e.offsetX))}
        onpointerleave={() => (at = -1)} onblur={() => (at = -1)} onkeydown={key}>
        {#each c.heat as [from, to], i (i)}<rect class="heat" x={from} y={box.top} width={to - from} height={box.h - box.top - box.bottom} />{/each}
        {#each [0, c.top / 2, c.top] as v (v)}
          <line class="grid" x1={box.left} x2={box.w} y1={c.y(v)} y2={c.y(v)} />
          <text x={box.left - 5} y={c.y(v) + 4} text-anchor="end">{v}</text>
        {/each}
        {#each c.days as d (d.time)}
          <line class="grid" x1={d.x} x2={d.x} y1={c.y(0)} y2={c.y(0) + 4} />
          {#if d.x < box.w - 26}<text x={d.x + 2} y={box.h - 3}>{day(d.time)}</text>{/if}
        {/each}
        {#if goal > 0}<line class="goal" x1={box.left} x2={box.w} y1={c.y(goal)} y2={c.y(goal)} />{/if}
        <path class="line" d={c.line} />
        {#if at >= 0}
          <line class="cross" x1={c.x(at)} x2={c.x(at)} y1={box.top} y2={c.y(0)} />
          {#if data.rh[at] !== null}<circle cx={c.x(at)} cy={c.y(data.rh[at])} r="4.5" />{/if}
        {/if}
      </svg>
      <p class="hint key"><i class="k-line"></i> % {#if goal > 0}<i class="k-goal"></i> {t('auto_chart_goal', { g: goal })}{/if} {#if c.heat.length}<i class="k-heat"></i> {t('auto_chart_heat')}{/if}</p>
    {:else if data}<p class="hint">{t('auto_chart_none')}</p>{/if}
  </div>
</figure>

<style>
  figure { margin: 14px 0 0; }
  figcaption { display: flex; justify-content: space-between; gap: 10px; font-size: 13px; color: var(--dim); min-height: 1.5em; }
  output { color: var(--fg); font-variant-numeric: tabular-nums; }
  svg { display: block; touch-action: pan-y; }
  text { fill: var(--dim); font-size: 11px; font-variant-numeric: tabular-nums; }
  .grid { stroke: var(--line); }
  .cross { stroke: var(--dim); }
  .goal { stroke: var(--fg); stroke-dasharray: 4 4; opacity: .6; }
  .line { fill: none; stroke: var(--acc); stroke-width: 2; stroke-linejoin: round; stroke-linecap: round; }
  .heat { fill: var(--warn); opacity: .22; }
  circle { fill: var(--acc); stroke: var(--card); stroke-width: 2; }
  .key { display: flex; flex-wrap: wrap; align-items: center; gap: 4px 6px; margin: 4px 0 0; font-size: 12px; }
  .key i { width: 14px; height: 0; border-top: 2px solid var(--acc); }
  .key i:not(:first-child) { margin-left: 8px; }
  .key .k-goal { border-top: 1px dashed var(--fg); opacity: .7; }
  .key .k-heat { height: 10px; border: 0; background: var(--warn); opacity: .35; }
</style>
