<script>
  // Event list of the device since the last start; only loaded when expanded.
  import { api } from '../lib/api.svelte.js';
  import { t, fmt } from '../lib/i18n.svelte.js';
  import { eventText, eventTime } from '../lib/events.js';

  let open = $state(false);
  let list = $state(null);
  let error = $state('');

  async function load() {
    const r = await api('/api/events');
    if (r.ok) { list = r.data; error = ''; } else error = t(r.data.error || 'failed');
  }
  function toggle(e) {
    open = e.currentTarget.open;
    if (open) load();
  }
</script>

<section>
  <details ontoggle={toggle}>
    <summary>{t('ev_title')}</summary>
    <p class="hint">{t('ev_hint')} <button class="small sec" onclick={load}>{t('ev_reload')}</button></p>
    {#if error}<div class="msg err">{error}</div>{/if}
    {#if list}
      <ul class="events">
        {#each list.events as e, i (i)}
          <li class={{ warn: ['login_failed', 'update_failed', 'printer_down', 'wifi_down', 'hms', 'crash'].includes(e.kind) }}>
            <time>{eventTime(e, list.uptime_s, Date.now())}</time>
            <span>{eventText(e, t, fmt)}{#if e.repeat}<span class="hint gap">×{e.repeat}</span>{/if}</span>
          </li>
        {/each}
      </ul>
    {/if}
  </details>
</section>

<style>
  summary { cursor: pointer; font-size: 17px; }
  /* The first column is as wide as the longest time, the same for all lines. */
  .events { list-style: none; margin: 8px 0 0; padding: 0; max-height: 420px; overflow-y: auto; display: grid; grid-template-columns: max-content minmax(0, 1fr); align-content: start; column-gap: 14px; }
  li { display: grid; grid-column: 1 / -1; grid-template-columns: subgrid; padding: 4px 0; border-top: 1px solid var(--line); font-size: 14px; }
  time { white-space: nowrap; color: var(--dim); font-variant-numeric: tabular-nums; }
  .warn span:first-of-type { color: var(--warn); }
</style>
