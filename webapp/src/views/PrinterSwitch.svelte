<script>
  // Selector for several printers; empty with a single printer.
  import { printers, select, several } from '../lib/printers.svelte.js';
  import { lamp } from '../lib/printers.js';
  import { t, tJob, tLink } from '../lib/i18n.svelte.js';

  const state = (p) => (p.link !== 'online' ? tLink(p.link) : p.job_state ? tJob(p.job_state) : tLink(p.link));
</script>

{#if several()}
  <div class="switch" role="group" aria-label={t('printer_choose')}>
    {#each printers.list as p (p.id)}
      <button type="button" class={['small', p.id !== printers.id && 'sec']} aria-pressed={p.id === printers.id} title={state(p)} onclick={() => select(p.id)}>
        <span class={['lamp', lamp(p)]}></span><span class="n">{p.name || `${t('printer')} ${p.id + 1}`}</span>
        {#if p.link === 'online' && p.job_state === 'RUNNING' && p.percent >= 0}<span class="pct">{p.percent} %</span>{/if}
      </button>
    {/each}
  </div>
{/if}

<style>
  .switch { display: flex; gap: 8px; flex-wrap: wrap; margin-bottom: 12px; }
  button { display: inline-flex; align-items: center; gap: 7px; max-width: 100%; }
  .n { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .pct { font-variant-numeric: tabular-nums; opacity: .8; }
  .lamp { flex: none; width: 9px; height: 9px; border-radius: 50%; border: 1px solid #0006; background: var(--ok); }
  .lamp.warn { background: var(--warn); }
  .lamp.bad { background: var(--bad); }
</style>
