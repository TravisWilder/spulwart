<script>
  import { onMount, tick, untrack } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { alphabetical, blockEnd, dragTo, parentAt, rowsOf, sameName, shortName, step, takesOthers, treeOf } from '../lib/storage.js';

  // locations: as the device lists them. Order and tree are saved for the device, so the display and every list follow.
  let { locations, onsaved, onclose } = $props();
  let list = $state.raw(untrack(() => rowsOf(treeOf(locations))));   // { name, depth }
  const takes = (name) => takesOthers(locations, locations.find((l) => sameName(l.name, name)));
  let error = $state('');
  let busy = $state(false);
  let dragged = $state(null);   // { name, x, depth }: what is being dragged, and where that began
  let dlg, rows;
  const from = $derived(dragged ? list.findIndex((r) => r.name === dragged.name) : -1);
  const to = $derived(from < 0 ? -1 : blockEnd(list, from));

  const WAYS = [
    { way: 'up', text: 'loc_order_up', d: 'M8 13V3M4 7l4-4 4 4' }, { way: 'down', text: 'loc_order_down', d: 'M8 3v10M4 9l4 4 4-4' },
    { way: 'out', text: 'loc_order_out', d: 'M13 8H3M7 4L3 8l4 4' }, { way: 'in', text: 'loc_order_in', d: 'M3 8h10M9 4l4 4-4 4' },
  ];
  const INDENT = 18;   // pixels per level

  // The buttons travel with their row: keep the focus there, so that pressing again goes on.
  async function press(e, i, way) {
    const row = e.currentTarget.closest('li');
    list = step(list, i, way, takes);
    await tick();
    row.scrollIntoView({ block: 'nearest' });
    (row.querySelector(`.${way}:enabled`) ?? row.querySelector('button:enabled'))?.focus();
  }

  // Dragging with mouse or finger. The list catches the pointer, not the row: a row loses it when it moves.
  function grab(e, { name, depth }) {
    if (e.button !== 0) return;
    e.preventDefault();
    rows.setPointerCapture(e.pointerId);
    dragged = { name, depth, x: e.clientX };
  }
  async function drag(e) {
    if (dragged === null) return;
    const over = [...rows.children].findIndex((r) => { const b = r.getBoundingClientRect(); return e.clientY >= b.top && e.clientY < b.bottom; });
    if (over < 0) return;
    const next = dragTo(list, from, over, dragged.depth + Math.round((e.clientX - dragged.x) / INDENT), takes);
    if (next.every((r, i) => r.name === list[i].name && r.depth === list[i].depth)) return;
    list = next;
    await tick();
    rows.children[from]?.scrollIntoView({ block: 'nearest' });
  }

  async function save(e) {
    e.preventDefault();
    busy = true;
    const r = await api('/api/location/order', { names: list.map((x) => x.name), parents: list.map((_, i) => parentAt(list, i)) });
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
        {#each list as { name, depth }, i (name)}
          <li class={[i >= from && i < to && 'dragged']} style="padding-left:{2 + depth * INDENT}px">
            <span class="grip" title={t('loc_order_drag')} onpointerdown={(e) => grab(e, list[i])} role="presentation">
              <svg viewBox="0 0 16 16" fill="currentColor" aria-hidden="true"><circle cx="5.5" cy="3.5" r="1.2"/><circle cx="10.5" cy="3.5" r="1.2"/><circle cx="5.5" cy="8" r="1.2"/><circle cx="10.5" cy="8" r="1.2"/><circle cx="5.5" cy="12.5" r="1.2"/><circle cx="10.5" cy="12.5" r="1.2"/></svg>
            </span>
            <span class="name" title={name}>{shortName(name, list[parentAt(list, i)]?.name)}</span>
            {#each WAYS as { way, text, d } (way)}
              <button type="button" class={['sec', 'icon', way]} disabled={!step(list, i, way, takes)} title={t(text)} aria-label={`${t(text)}: ${name}`} onclick={(e) => press(e, i, way)}>
                <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path {d}/></svg>
              </button>
            {/each}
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
  li { display: flex; align-items: center; gap: 4px; padding: 4px 2px; border-top: 1px solid color-mix(in srgb, var(--line) 50%, transparent); }
  li:first-child { border-top: 0; }
  li.dragged { background: var(--hover); border-radius: 6px; }
  .grip { padding: 8px 6px; line-height: 0; color: var(--dim); cursor: grab; touch-action: none; }
  .dragged .grip { cursor: grabbing; }
  .grip svg { width: 16px; height: 16px; }
  .name { flex: 1; min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .dlg-foot .msg { margin: 0; }
</style>
