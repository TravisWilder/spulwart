<script>
  // The tab "History" of the window of a spool: what happened to it, the newest first.
  import { onMount } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t, fmt, ui } from '../lib/i18n.svelte.js';
  import { GROUPS, historyRows } from '../lib/history.js';
  import { live } from '../lib/live.svelte.js';

  let { id } = $props();

  let entries = $state(null);
  let error = $state('');
  let group = $state('');
  const rows = $derived(entries ? historyRows(entries, group, { t, fmt, lang: ui.lang }) : []);
  const complete = $derived(['created', 'taken_off'].includes(entries?.[0]?.kind));

  async function load() {
    const r = await api(`/api/spool/history?id=${id}`);
    if (r.ok) entries = r.data.entries;
    error = r.ok ? '' : t(r.data.error || 'failed');
  }
  onMount(load);
  // Something was changed elsewhere meanwhile. The device writes an entry a moment after the change.
  let seen;
  $effect(() => {
    const now = live.st.inventory;
    if (seen !== undefined && now !== seen) {
      const later = setTimeout(load, 500);
      seen = now;
      return () => clearTimeout(later);
    }
    seen = now;
  });
</script>

{#if error}<div class="msg err">{error}</div>{/if}
{#if entries === null}
  {#if !error}<p class="hint">{t('working')}</p>{/if}
{:else}
  <div class="chips" role="group" aria-label={t('hist_filter')}>
    {#each ['', ...Object.keys(GROUPS)] as g (g)}
      <button type="button" class={['small sec', group === g && 'on']} aria-pressed={group === g} onclick={() => (group = g)}>{t(`hist_${g || 'all'}`)}</button>
    {/each}
  </div>
  {#if rows.length}
    <ul class="list">
      {#each rows as r, i (i)}
        <li class={[r.day && 'day', r.warn && 'warn']}>
          <span class="d">{r.day}</span>
          <span class="t" title={r.full}>{r.time}</span>
          <span class="e"><b>{r.title}</b> {r.what}{#if r.detail}<span class="x">{r.detail}</span>{/if}</span>
          <span class="g">{r.change}</span>
          <span class="l" title={r.left && t('remaining')}>{r.left}</span>
        </li>
      {/each}
    </ul>
  {:else}<p class="hint">{t(entries.length ? 'hist_none_here' : 'hist_none')}</p>{/if}
  <p class="hint">{t(complete ? 'hist_limit' : 'hist_since')}</p>
{/if}

<style>
  .chips { display: flex; gap: 6px; flex-wrap: wrap; margin: 10px 0 4px; }
  .chips button { border-radius: 12px; padding: 3px 10px; color: var(--dim); }
  .chips .on { border-color: var(--acc); color: var(--acc); }
  .list { list-style: none; margin: 0; padding: 0; display: grid; grid-template-columns: max-content max-content minmax(0, 1fr) max-content max-content; column-gap: 12px; font-size: 14px; }
  li { display: grid; grid-column: 1 / -1; grid-template-columns: subgrid; padding: 7px 0; border-top: 1px solid color-mix(in srgb, var(--line) 50%, transparent); align-items: baseline; }
  li.day { border-top-color: var(--line); }
  li:first-child { border-top: 0; }
  .d { font-weight: 600; font-variant-numeric: tabular-nums; }
  .t { color: var(--dim); font-variant-numeric: tabular-nums; }
  .e { overflow-wrap: anywhere; }
  .x { color: var(--dim); font-size: 13px; display: block; }
  .g, .l { text-align: right; font-variant-numeric: tabular-nums; white-space: nowrap; }
  .l { color: var(--dim); }
  .warn b { color: var(--warn); }
  @media (max-width: 600px) {
    .list { column-gap: 8px; }
    .l { display: none; }
  }
</style>
