<script>
  import Events from './Events.svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { at, printers, setList } from '../lib/printers.svelte.js';
  import PrinterPanel from './PrinterPanel.svelte';
  import UsagePanel from './UsagePanel.svelte';

  let s = $state(null);

  async function load() {
    const r = await api(at('/api/status'), undefined, { timeout: 5000 });
    if (!r.ok) return;
    setList(r.data.printers);
    if (!s || (r.data.printer.id ?? 0) === printers.id) s = r.data;   // discard a reply for the previously selected printer
  }

  $effect(() => { void printers.id; return poll(load, 2000); });   // re-read right away when switching
</script>

{#if s}
  <PrinterPanel {s} reload={load} />
  <UsagePanel />
  <Events />
{:else}
  <section class="hint">{t('working')}</section>
{/if}
