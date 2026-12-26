<script>
  import { onMount } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { at, current, printers, several } from '../lib/printers.svelte.js';
  import { loadViews, money, views } from '../lib/views.svelte.js';

  let u = $state(null);

  async function load() {
    const r = await api(at('/api/usage'), undefined, { timeout: 5000 });
    if (r.ok && r.data.current && (r.data.printer ?? 0) === printers.id) u = r.data;
  }
  $effect(() => { void printers.id; return poll(load, 5000); });

  const g1 = (v) => (Math.round(v * 10) / 10).toLocaleString(undefined, { maximumFractionDigits: 1 });
  const when = (ts) => (ts ? new Date(ts * 1000).toLocaleString(undefined, { dateStyle: 'short', timeStyle: 'short' }) : t('usage_no_time'));
  const c = $derived(u?.current);
  const total = (items) => items.reduce((a, x) => a + (x.cost ?? 0), 0);
  const planned = $derived(c?.lines ? total(c.lines) : 0);
  onMount(() => { if (!views.loaded) loadViews(); });   // currency
  let busy = $state(false);
  async function refetch() {
    busy = true;
    await api(at('/api/usage/refetch'), {});
    await load();
    busy = false;
  }
  const outcome = (h) => (h.outcome === 'failed' ? t('usage_out_failed', { p: h.percent }) : t('usage_out_' + h.outcome));
</script>

{#if u}
  <section>
    <h2>{t('usage')}{#if several()}{' · '}<span data-private>{current()?.name}</span>{/if}</h2>
    {#if c.active}
      <h3>{t('usage_job')}{c.name ? `: ${c.name}` : ''}</h3>
      <p class="hint">{t('usage_src_' + c.source, { file: c.file ?? '', plate: c.plate || '?' })}</p>
      {#if c.source === 'file' && c.layers && c.layers !== 'none'}
        <p class="hint">{t('usage_layers_' + c.layers, { n: c.layer_count ?? '?', l: c.layer ?? 0 })}</p>
      {/if}
      {#if c.source !== 'pending'}
        <div class="row"><button class="small sec" disabled={busy} onclick={refetch}>{t('usage_refetch')}</button></div>
      {/if}
      {#if c.lines.length}
        <div class="table-wrap">
          <table>
            <thead><tr><th>{t('usage_slot')}</th><th>{t('usage_spool')}</th><th class="num">{t('usage_planned')}</th><th class="num">{t('usage_so_far')}</th>{#if planned > 0}<th class="num">{t('usage_cost')}</th>{/if}</tr></thead>
            <tbody>
              {#each c.lines as l, i (i)}
                <tr>
                  <td>{l.slot_name}{#if l.from_layer !== undefined}<div class="hint">{t(l.runout ? 'usage_refill_out' : 'usage_refill', { n: l.from_layer })}</div>{/if}</td>
                  <td>{#if l.spool}#{l.spool}{:else}<span class="hint">{t('usage_no_spool')}</span>{/if}</td>
                  <td class="num">{l.grams !== undefined ? g1(l.grams) + ' g' : '–'}</td>
                  <td class="num">{l.live_g !== undefined ? g1(l.live_g) + ' g' : '–'}</td>
                  {#if planned > 0}<td class="num">{l.cost !== undefined ? money(l.cost) : '–'}</td>{/if}
                </tr>
              {/each}
              {#if planned > 0 && c.lines.length > 1}<tr><td colspan="4" class="num hint">{t('usage_total')}</td><td class="num"><b>{money(planned)}</b></td></tr>{/if}
            </tbody>
          </table>
        </div>
      {:else}
        <p class="hint">{t('usage_no_lines')}</p>
      {/if}
    {/if}

    <h3>{t('usage_history')}</h3>
    {#if u.history.length}
      <ul class="usage-hist">
        {#each u.history as h, i (i)}
          <li>
            <span class="hint when">{when(h.time)}</span>
            <span class="what"><span>{h.name || t('usage_unnamed')}</span>
              {#each h.items as it, k (k)}
                <span class="badge" title={it.from_layer !== undefined ? t('usage_refill', { n: it.from_layer }) : undefined}>#{it.spool}
                  {it.g !== undefined ? `−${g1(it.g)} g` : ''}{it.emptied ? ` ${t('usage_emptied')}` : ''}{it.weigh ? ` ${t('usage_weigh')}` : ''}{it.from_layer !== undefined ? ` ${t('usage_from', { n: it.from_layer })}` : ''}</span>
              {/each}
              {#if total(h.items) > 0}<span class="hint">{money(total(h.items))}</span>{/if}
              {#if h.source === 'layers'}<span class="hint">{t('usage_exact')}</span>{/if}
            </span>
            <span class={['out', h.outcome]}>{outcome(h)}</span>
          </li>
        {/each}
      </ul>
    {:else}
      <p class="hint">{t('usage_none')}</p>
    {/if}
  </section>
{/if}

<style>
  .usage-hist { list-style: none; padding: 0; margin: 0; display: grid; grid-template-columns: max-content minmax(0, 1fr) max-content; }
  .usage-hist li { display: grid; grid-column: 1 / -1; grid-template-columns: subgrid; column-gap: 16px; align-items: baseline; padding: 7px 0; border-bottom: 1px solid var(--line); }
  .usage-hist li:last-child { border-bottom: 0; }
  .when { font-variant-numeric: tabular-nums; }
  .what { display: flex; flex-wrap: wrap; gap: 3px 6px; align-items: baseline; overflow-wrap: anywhere; }
  .out { font-size: 13px; color: var(--dim); text-align: right; }
  .out.finished { color: var(--ok); }
  .out.failed { color: var(--warn); }
  @media (max-width: 600px) {
    .usage-hist { grid-template-columns: minmax(0, 1fr) max-content; }
    .what { grid-column: 1 / -1; grid-row: 1; }
  }
  h3 { font-size: 15px; margin: 12px 0 4px; }
</style>
