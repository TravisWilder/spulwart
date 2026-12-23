<script>
  import { api, poll } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { at, current, printers, several } from '../lib/printers.svelte.js';

  let u = $state(null);

  async function load() {
    const r = await api(at('/api/usage'), undefined, { timeout: 5000 });
    if (r.ok && r.data.current && (r.data.printer ?? 0) === printers.id) u = r.data;
  }
  $effect(() => { void printers.id; return poll(load, 5000); });

  const g1 = (v) => (Math.round(v * 10) / 10).toLocaleString(undefined, { maximumFractionDigits: 1 });
  const when = (ts) => (ts ? new Date(ts * 1000).toLocaleString(undefined, { dateStyle: 'short', timeStyle: 'short' }) : '');
  const c = $derived(u?.current);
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
      <h3>{t('usage_job')}: {c.name}</h3>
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
            <thead><tr><th>{t('usage_slot')}</th><th>{t('usage_spool')}</th><th class="num">{t('usage_planned')}</th><th class="num">{t('usage_so_far')}</th></tr></thead>
            <tbody>
              {#each c.lines as l (l.filament)}
                <tr>
                  <td>{l.slot_name}</td>
                  <td>{#if l.spool}#{l.spool}{:else}<span class="hint">{t('usage_no_spool')}</span>{/if}</td>
                  <td class="num">{l.grams !== undefined ? g1(l.grams) + ' g' : '–'}</td>
                  <td class="num">{l.live_g !== undefined ? g1(l.live_g) + ' g' : '–'}</td>
                </tr>
              {/each}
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
            <span class="hint">{when(h.time)}</span> {h.name} · {outcome(h)}{#if h.source === 'layers'} · {t('usage_exact')}{/if}
            {#each h.items as it (it.spool)}
              <span class="badge gap">#{it.spool} {it.weigh ? t('usage_weigh') : `−${g1(it.g)} g`}</span>
            {/each}
          </li>
        {/each}
      </ul>
    {:else}
      <p class="hint">{t('usage_none')}</p>
    {/if}
  </section>
{/if}

<style>
  .usage-hist { list-style: none; padding: 0; margin: 0; }
  .usage-hist li { padding: 4px 0; border-bottom: 1px solid var(--line); }
  h3 { font-size: 15px; margin: 12px 0 4px; }
</style>
