<script>
  // Console log of the device since the last start (/api/log): live view, filter by level, download.
  // The log is shown as the device wrote it.
  import { onMount, tick } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { levelOf, keep, append } from '../lib/log.js';

  let lines = $state([]);
  let next = 0;
  let live = $state(true);
  let min = $state('');
  let error = $state('');
  let busy = false;
  let box = $state();
  const shown = $derived(keep(lines, min));

  async function load() {
    if (busy) return;
    busy = true;
    try {
      for (let i = 0; i < 20; i++) {   // the device answers in parts
        const r = await api('/api/log?since=' + next);
        if (!r.ok) { error = t(r.data.error || 'failed'); return; }
        error = '';
        const atEnd = !box || box.scrollHeight - box.scrollTop - box.clientHeight < 40;
        if (r.data.end < next) lines = [];   // the device has restarted
        if (r.data.text) lines = append(lines, next, r.data).lines;
        next = r.data.next;
        if (r.data.text && atEnd) { await tick(); if (box) box.scrollTop = box.scrollHeight; }
        if (r.data.next >= r.data.end) return;
      }
    } finally {
      busy = false;
    }
  }

  function download() {
    const url = URL.createObjectURL(new Blob([shown.join('\n') + '\n'], { type: 'text/plain' }));
    const a = document.createElement('a');
    a.href = url;
    a.download = 'spulwart-log.txt';
    a.click();
    URL.revokeObjectURL(url);
  }

  onMount(() => {
    load();
    const timer = setInterval(() => { if (live && !document.hidden) load(); }, 2000);
    return () => clearInterval(timer);
  });
</script>

<section>
  <h2>{t('set_log')}</h2>
  <p class="hint">{t('log_hint')}</p>
  <div class="bar">
    <label class="check"><input type="checkbox" bind:checked={live}> {t('log_live')}</label>
    <label>{t('log_level')}
      <select bind:value={min}>
        <option value="">{t('log_all')}</option>
        <option value="I">{t('log_info')}</option>
        <option value="W">{t('log_warn')}</option>
        <option value="E">{t('log_err')}</option>
      </select>
    </label>
    <button class="small sec" onclick={load}>{t('ev_reload')}</button>
    <button class="small sec" onclick={download} disabled={!shown.length}>{t('log_download')}</button>
  </div>
  {#if error}<div class="msg err">{error}</div>{/if}
  <pre bind:this={box} aria-label={t('set_log')}>{#each shown as l, i (i)}<span class={levelOf(l)}>{l}{'\n'}</span>{/each}</pre>
</section>

<style>
  .bar { display: flex; flex-wrap: wrap; align-items: center; gap: 12px; margin: 8px 0; }
  .bar label { display: flex; align-items: center; gap: 6px; margin: 0; }
  .bar select { width: auto; }
  pre { margin: 0; padding: 8px; height: 60vh; overflow: auto; border: 1px solid var(--line); border-radius: 6px; font-size: 12px; line-height: 1.35; white-space: pre-wrap; word-break: break-all; }
  .E { color: var(--bad); }
  .W { color: var(--warn); }
  .D, .V { color: var(--dim); }
</style>
