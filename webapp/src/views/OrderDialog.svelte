<script>
  import { onMount, tick, untrack } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { alphabetical, moved } from '../lib/storage.js';

  // names: the storage locations in their present order. Saved for the device, so the display and every list follow it.
  let { names, onsaved, onclose } = $props();
  let list = $state(untrack(() => [...names]));
  let error = $state('');
  let busy = $state(false);
  let dragged = $state(null);   // name of the location that is being dragged
  let dlg, rows;

  // The buttons travel with their row: keep the focus there, so that pressing again goes on.
  async function step(e, i, by) {
    const row = e.currentTarget.closest('li');
    list = moved(list, i, i + by);
    await tick();
    row.scrollIntoView({ block: 'nearest' });
    (row.querySelector(by < 0 ? '.up:enabled' : '.down:enabled') ?? row.querySelector('button:enabled'))?.focus();
  }

  // Dragging with mouse or finger. The list catches the pointer, not the row: a row loses it when it moves.
  function grab(e, name) {
    if (e.button !== 0) return;
    e.preventDefault();
    rows.setPointerCapture(e.pointerId);
    dragged = name;
  }
  async function drag(e) {
    if (dragged === null) return;
    const to = [...rows.children].findIndex((r) => { const b = r.getBoundingClientRect(); return e.clientY >= b.top && e.clientY < b.bottom; });
    const from = list.indexOf(dragged);
    if (to < 0 || to === from) return;
    list = moved(list, from, to);
    await tick();
    rows.children[to]?.scrollIntoView({ block: 'nearest' });
  }

  async function save(e) {
    e.preventDefault();
    busy = true;
    const r = await api('/api/location/order', { names: list });
    busy = false;
    if (r.ok) onsaved(); else error = t(r.data.error || 'failed');
  }

  onMount(() => dlg.showModal());
</script>

<dialog bind:this={dlg} onclose={onclose} class="narrow">
  <form onsubmit={save}>
    <div class="dlg-head">
      <h2>{t('loc_order_title')}</h2>
      <button type="button" class="sec icon" title={t('close')} aria-label={t('close')} onclick={() => dlg.close()}>
        <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" aria-hidden="true"><path d="M4 4l8 8M12 4l-8 8"/></svg>
      </button>
    </div>
    <div class="dlg-body">
      <p class="hint">{t('loc_order_hint')}</p>
      <div class="row"><button type="button" class="small sec" onclick={() => (list = alphabetical(list))}>{t('loc_order_abc')}</button></div>
      <ol bind:this={rows} onpointermove={drag} onpointerup={() => (dragged = null)} onpointercancel={() => (dragged = null)}>
        {#each list as name, i (name)}
          <li class={[dragged === name && 'dragged']}>
            <span class="grip" title={t('loc_order_drag')} onpointerdown={(e) => grab(e, name)} role="presentation">
              <svg viewBox="0 0 16 16" fill="currentColor" aria-hidden="true"><circle cx="5.5" cy="3.5" r="1.2"/><circle cx="10.5" cy="3.5" r="1.2"/><circle cx="5.5" cy="8" r="1.2"/><circle cx="10.5" cy="8" r="1.2"/><circle cx="5.5" cy="12.5" r="1.2"/><circle cx="10.5" cy="12.5" r="1.2"/></svg>
            </span>
            <span class="name" title={name}>{name}</span>
            <button type="button" class="sec icon up" disabled={i === 0} title={t('loc_order_up')} aria-label={`${t('loc_order_up')}: ${name}`} onclick={(e) => step(e, i, -1)}>
              <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M8 13V3M4 7l4-4 4 4"/></svg>
            </button>
            <button type="button" class="sec icon down" disabled={i === list.length - 1} title={t('loc_order_down')} aria-label={`${t('loc_order_down')}: ${name}`} onclick={(e) => step(e, i, 1)}>
              <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M8 3v10M4 9l4 4 4-4"/></svg>
            </button>
          </li>
        {/each}
      </ol>
    </div>
    <div class="dlg-foot">
      <button type="submit" disabled={busy}>{t('save')}</button>
      <button type="button" class="sec" onclick={() => dlg.close()}>{t('cancel')}</button>
      {#if error}<span class="msg err">{error}</span>{/if}
    </div>
  </form>
</dialog>

<style>
  p.hint { margin: 8px 0 0; }
  ol { list-style: none; margin: 10px 0 0; padding: 0; }
  li { display: flex; align-items: center; gap: 6px; padding: 4px 2px; border-top: 1px solid color-mix(in srgb, var(--line) 50%, transparent); }
  li:first-child { border-top: 0; }
  li.dragged { background: var(--hover); border-radius: 6px; }
  .grip { padding: 8px 6px; line-height: 0; color: var(--dim); cursor: grab; touch-action: none; }
  .dragged .grip { cursor: grabbing; }
  .grip svg { width: 16px; height: 16px; }
  .name { flex: 1; min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .dlg-foot .msg { margin: 0; }
</style>
