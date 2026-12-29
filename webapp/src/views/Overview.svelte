<script>
  import { api } from '../lib/api.svelte.js';
  import { fetchSpools, followInventory } from '../lib/live.svelte.js';
  import { t, ui } from '../lib/i18n.svelte.js';
  import { countOf, worthOf } from '../lib/spools.js';
  import { money, views, loadViews, saveViews } from '../lib/views.svelte.js';
  import { FIELDS, MEASURES, MAX_CHARTS, chartRows, validCharts } from '../lib/dashboard.js';
  import { GROUPS, UNDATED, dryAge, dryState, dryText, isUndated, validLimits } from '../lib/care.js';
  import { parseFilter } from '../lib/filter.js';
  import { filterHash } from '../lib/route.js';
  import SpoolEditor from './SpoolEditor.svelte';

  // Overview of the inventory: key figures, remaining weight by material and brand, low filament.
  let spools = $state([]);
  let loaded = $state(false);
  let error = $state('');
  let note = $state('');       // what happened at the printer with an edited spool
  let editor = $state();       // the window of a spool
  const low = $derived(views.low);

  const settings = loadViews();
  const load = followInventory(async () => {
    const [r] = await Promise.all([fetchSpools(), settings]);
    if (r.ok) spools = r.data.spools; else if (!loaded) error = t(r.data.error || 'failed');
    loaded = true;
    return r.data.generation;
  });

  const active = $derived(spools.filter((s) => !s.archived));
  const known = $derived(active.filter((s) => s.remaining_g >= 0));
  const totalG = $derived(known.reduce((a, s) => a + s.remaining_g * countOf(s), 0));
  const sum = (list) => list.reduce((a, s) => a + countOf(s), 0);
  const total = $derived(sum(active));
  const lowList = $derived(known.filter((s) => s.remaining_g < low).sort((a, b) => a.remaining_g - b.remaining_g));
  const weighList = $derived(active.filter((s) => s.weigh_needed));
  const DRY_ORDER = { due: 0, soon: 1 };
  const dampList = $derived(active.map((s) => ({ s, state: dryState(s, views.care) })).filter((x) => x.state in DRY_ORDER)
    .sort((a, b) => DRY_ORDER[a.state] - DRY_ORDER[b.state] || a.s.dried - b.s.dried));
  const anyDried = $derived(active.some((s) => s.dried > 0));
  const undated = $derived(active.filter(isUndated).length);
  async function setLimit(group, i, e) {
    const next = $state.snapshot(views.care);
    next[group][i] = Number(e.target.value);
    // Red not before yellow: the other one moves along.
    if (next[group][0] > next[group][1]) next[group][1 - i] = next[group][i];
    if (validLimits(next)[group].join() !== next[group].join()) { e.target.value = views.care[group][i]; return; }
    const r = await saveViews(() => ({ care: next }));
    if (!r.ok) error = t(r.data.error || 'failed');
  }
  const totalValue = $derived(active.reduce((a, s) => a + worthOf(s), 0));
  const noPrice = $derived(sum(active.filter((s) => !(s.price > 0))));
  const unknownCount = $derived(total - sum(known));

  // Charts: field, measure, filter and number of rows are configurable.
  let editing = $state(null);   // copy of the charts while customizing
  const charts = $derived(editing ?? views.charts);
  const ctx = $derived({ low, care: views.care });
  const nameOf = (c, r) => (r.rest ? t('ch_rest', { n: r.n }) : r.key === '' ? t('ov_none') : c.field === 'color' ? t('fam_' + r.key) : r.key);
  const shownValue = (c, v) => (MEASURES[c.measure].kg ? kg(v) : MEASURES[c.measure].money ? money(v) : grams(v));
  const chartTitle = (c) => t('ch_title', { measure: t(MEASURES[c.measure].title), field: t(FIELDS[c.field].title) }) + (c.q ? ` · ${c.q}` : '');
  function move(i, by) {
    const [c] = editing.splice(i, 1);
    editing.splice(i + by, 0, c);
  }
  async function saveCharts() {
    const charts = validCharts($state.snapshot(editing));
    const r = await saveViews(() => ({ charts }));
    if (r.ok) { editing = null; error = ''; } else error = t(r.data.error || 'failed');
  }

  const kg = (g) => (g / 1000).toLocaleString(undefined, { minimumFractionDigits: 1, maximumFractionDigits: 1 });
  const grams = (g) => g.toLocaleString();
  async function setLow(e) {
    const v = Number(e.target.value);
    if (!(v > 0 && v <= 5000)) return;
    const r = await saveViews(() => ({ low: v }));
    if (!r.ok) error = t(r.data.error || 'failed');
  }
  const name = (s) => [s.material, s.subtype, s.brand, s.color_name].filter(Boolean).join(' · ');
  const maxOf = (rows) => Math.max(1, ...rows.filter((r) => !r.rest).map((r) => r.value));
</script>

{#snippet chart(c)}
  {const rows = $derived(chartRows(spools, c, ctx))}
  <h3>{chartTitle(c)}</h3>
  {#if !rows.length}<p class="hint">{t('ov_nothing')}</p>{:else}
    <table class="ov">
      <thead><tr><th></th><th class="num">{t('ov_spools')}</th>{#if c.measure !== 'count'}<th class="num">{MEASURES[c.measure].money ? views.currency : t('ov_kg')}</th>{/if}<th class="barcol"></th></tr></thead>
      <tbody>
        {#each rows as r (r.rest ? '…' : r.key)}
          {const label = $derived(nameOf(c, r))}
          <tr title={`${label}: ${shownValue(c, r.value)}${MEASURES[c.measure].kg ? ' kg' : ''}, ${r.count} ${t('ov_spools')}`}>
            <td>{#if r.rest}<span class="hint">{label}</span>{:else}<a href={filterHash(r.q)}>{label}</a>{/if}</td>
            <td class="num">{r.count}</td>
            {#if c.measure !== 'count'}<td class="num">{shownValue(c, r.value)}</td>{/if}
            <td class="barcol">{#if !r.rest}<span class="bar" style="width:{(r.value / maxOf(rows)) * 100}%"></span>{/if}</td>
          </tr>
        {/each}
      </tbody>
    </table>
  {/if}
{/snippet}

<section>
  <h2>{t('nav_overview')}</h2>
  {#if error}<div class="msg err">{error}</div>{/if}
  {#if note}<div class="msg ok">{note}</div>{/if}
  {#if !loaded}
    <p class="hint">{t('working')}</p>
  {:else}
    <div class="kpis">
      <div class="kpi"><div class="v">{total}</div><div class="k">{t('ov_active')}</div></div>
      <div class="kpi"><div class="v">{kg(totalG)} kg</div><div class="k">{t('ov_total')}{#if unknownCount}<br><span class="hint">{t('ov_unknown', { n: unknownCount })}</span>{/if}</div></div>
      {#if totalValue > 0}<div class="kpi"><div class="v">{money(totalValue)}</div><div class="k">{t('ov_value')}{#if noPrice}<br><span class="hint">{t('ov_no_price', { n: noPrice })}</span>{/if}</div></div>{/if}
      <div class="kpi"><div class={['v', lowList.length && 'warn']}>{lowList.length ? '⚠ ' : ''}{lowList.length}</div><div class="k">{t('ov_low', { g: low })}</div></div>
      <div class="kpi"><div class={['v', weighList.length && 'warn']}>{weighList.length ? '⚖ ' : ''}{weighList.length}</div><div class="k">{t('ov_weigh')}</div></div>
      <div class="kpi"><div class={['v', dampList.length && 'warn']}>{dampList.length}</div><div class="k">{t('ov_damp')}</div></div>
    </div>

    {#if lowList.length || weighList.length || anyDried}
      <div class="two">
        <div class="card">
          <h3>⚠ {t('ov_low_list', { g: low })}</h3>
          <label class="inline">{t('ov_threshold')} <input type="number" min="1" max="5000" value={low} onchange={setLow}> g</label>
          {#if lowList.length}
            <ul class="plain">
              {#each lowList as s (s.id)}
                <li><a href={'#spool=' + s.id} title={t('slot_edit')} onclick={(e) => editor.open(e, s)}><b>#{s.id}</b></a> {name(s)} <span class="num right">{grams(s.remaining_g)} g</span></li>
              {/each}
            </ul>
          {:else}<p class="hint">{t('ov_nothing')}</p>{/if}
        </div>
        <div class="card">
          <h3>⚖ {t('ov_weigh')}</h3>
          {#if weighList.length}
            <ul class="plain">
              {#each weighList as s (s.id)}
                <li><a href={'#spool=' + s.id} title={t('slot_edit')} onclick={(e) => editor.open(e, s)}><b>#{s.id}</b></a> {name(s)}</li>
              {/each}
            </ul>
          {:else}<p class="hint">{t('ov_nothing')}</p>{/if}
        </div>
        {#if anyDried}
          <div class="card">
            <h3>{t('ov_damp')}</h3>
            {#if dampList.length}
              <ul class="plain">
                {#each dampList as { s, state } (s.id)}
                  <li><a href={'#spool=' + s.id} title={t('slot_edit')} onclick={(e) => editor.open(e, s)}><b>#{s.id}</b></a> {name(s)} <span class={['right dry', state]} title={dryText(s, t)}>{t('care_since', { n: dryAge(s).days })}</span></li>
                {/each}
              </ul>
            {:else}<p class="hint">{t('ov_nothing')}</p>{/if}
            {#if undated}<p><a href={filterHash(UNDATED[ui.lang])}>{undated === 1 ? t('ov_undated_one') : t('ov_undated', { n: undated })}</a></p>{/if}
            <details>
              <summary>{t('care_limits')}</summary>
              <table class="ov limits">
                <thead><tr><th></th><th class="num">{t('care_soon')}</th><th class="num">{t('care_due')}</th></tr></thead>
                <tbody>
                  {#each Object.keys(GROUPS) as g (g)}
                    <tr><td>{t('care_group_' + g)}</td>
                      {#each [0, 1] as i (i)}
                        <td class="num"><input type="number" min="1" max="3650" aria-label={`${t('care_group_' + g)}: ${t(i ? 'care_due' : 'care_soon')}`} value={views.care[g][i]} onchange={(e) => setLimit(g, i, e)}></td>
                      {/each}</tr>
                  {/each}
                </tbody>
              </table>
              <p class="hint">{t('care_limits_hint')}</p>
            </details>
          </div>
        {/if}
      </div>
    {/if}

    <div class="row charts-head">
      <h3>{t('ch_heading')}</h3>
      {#if editing}
        <button class="small" onclick={saveCharts}>{t('save')}</button>
        <button class="small sec" onclick={() => (editing = null)}>{t('cancel')}</button>
        <button class="small sec" disabled={editing.length >= MAX_CHARTS} onclick={() => editing.push({ field: 'material', measure: 'left' })}>{t('ch_add')}</button>
      {:else}
        <button class="small sec" onclick={() => (editing = $state.snapshot(views.charts))}>{t('ch_edit')}</button>
      {/if}
    </div>
    <div class="two">
      {#each charts as c, i (i)}
        <div class="card">
          {#if editing}
            <div class="chart-edit">
              <label>{t('ch_measure')}<select bind:value={c.measure}>{#each Object.entries(MEASURES) as [k, m] (k)}<option value={k}>{t(m.title)}</option>{/each}</select></label>
              <label>{t('ch_field')}<select bind:value={c.field}>{#each Object.entries(FIELDS) as [k, x] (k)}<option value={k}>{t(x.title)}</option>{/each}</select></label>
              <label>{t('ch_top')}<input type="number" min="1" max="50" placeholder={t('ch_all')} bind:value={c.top}></label>
              <label class="wide">{t('ch_filter')}<input maxlength="200" placeholder="ist:bambu  rest>100g" bind:value={c.q}></label>
              {#each parseFilter(c.q).errors as e, k (k)}<div class="wide hint warn">{t(e.key, { w: e.word })}</div>{/each}
              <div class="wide row" style="margin:0">
                <button class="small sec" disabled={i === 0} title={t('ch_up')} aria-label={t('ch_up')} onclick={() => move(i, -1)}>↑</button>
                <button class="small sec" disabled={i === editing.length - 1} title={t('ch_down')} aria-label={t('ch_down')} onclick={() => move(i, 1)}>↓</button>
                <button class="small sec" onclick={() => editing.splice(i, 1)}>{t('ch_remove')}</button>
              </div>
            </div>
          {/if}
          {@render chart(c)}
        </div>
      {/each}
    </div>
  {/if}
</section>

<SpoolEditor bind:this={editor} {spools} onchanged={load}
  onmsg={(m) => { error = m.kind === 'err' ? m.text : ''; note = m.kind === 'err' ? '' : m.text; }} />

<style>
  .kpis { display: grid; grid-template-columns: repeat(auto-fit, minmax(150px, 1fr)); gap: 10px; margin-bottom: 12px; }
  .kpi { border: 1px solid var(--line); border-radius: 8px; padding: 10px 12px; background: var(--tint); }
  .kpi .v { font-size: 26px; font-weight: 600; font-variant-numeric: tabular-nums; }
  .kpi .v.warn { color: var(--warn); }
  .kpi .k { color: var(--dim); font-size: 13px; }
  .two { display: grid; grid-template-columns: repeat(auto-fit, minmax(300px, 1fr)); gap: 12px; margin-bottom: 12px; }
  .card { border: 1px solid var(--line); border-radius: 8px; padding: 8px 12px; min-width: 0; background: var(--tint); }
  h3 { font-size: 15px; margin: 4px 0 8px; }
  table.ov { width: 100%; border-collapse: collapse; }
  table.ov td, table.ov th { padding: 3px 6px; border-bottom: 1px solid var(--line); }
  table.ov th { color: var(--dim); font-weight: normal; font-size: 12px; }
  .num { text-align: right; font-variant-numeric: tabular-nums; white-space: nowrap; }
  .barcol { width: 40%; }
  .bar { display: block; height: 10px; min-width: 2px; background: var(--acc); border-radius: 0 4px 4px 0; }
  ul.plain { list-style: none; padding: 0; margin: 0; }
  ul.plain li { display: flex; gap: 6px; padding: 3px 0; border-bottom: 1px solid var(--line); align-items: baseline; }
  .right { margin-left: auto; }
  .charts-head { align-items: center; margin: 4px 0 8px; }
  .charts-head h3 { margin: 0 auto 0 0; }
  table.ov a { color: inherit; text-decoration: none; }
  table.ov a:hover { text-decoration: underline; }
  .chart-edit { display: grid; grid-template-columns: 1fr 1fr 90px; gap: 6px 10px; padding-bottom: 8px; margin-bottom: 4px; border-bottom: 1px solid var(--line); }
  .chart-edit .wide { grid-column: 1 / -1; }
  .chart-edit .warn { color: var(--warn); }
  .chart-edit input, .chart-edit select { padding: 5px 8px; }
  .inline { display: flex; align-items: center; gap: 6px; font-size: 13px; color: var(--dim); margin-bottom: 6px; }
  .inline input { width: 80px; padding: 3px 6px; }
  .dry { font-size: 13px; white-space: nowrap; }
  .dry.soon { color: var(--warn); }
  .dry.due { color: var(--bad); }
  .limits input { width: 74px; padding: 3px 6px; text-align: right; }
  details { margin-top: 8px; }
  summary { cursor: pointer; color: var(--dim); font-size: 13px; }
  ul.plain a { text-decoration: none; }
  ul.plain a:hover { text-decoration: underline; }
</style>
