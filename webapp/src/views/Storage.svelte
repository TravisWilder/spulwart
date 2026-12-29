<script>
  import Swatches from './Swatches.svelte';
  import { onMount, tick } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { fetchSpools, followInventory } from '../lib/live.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { watchNfc } from '../lib/nfc.svelte.js';
  import { sameName, spoolsAt, freePlaces, ranges, slotMap, whereIs, treeOf, leavesOf, shortName, columnsOf } from '../lib/storage.js';
  import { countOf, isStock, placeText } from '../lib/spools.js';
  import { locationOf } from '../lib/route.js';
  import { light, setLight, show } from '../lib/light.svelte.js';
  import LocationDialog from './LocationDialog.svelte';
  import OrderDialog from './OrderDialog.svelte';
  import Bulb from './Bulb.svelte';
  import Pencil from './Pencil.svelte';
  import SpoolEditor from './SpoolEditor.svelte';

  let locations = $state([]);
  let spools = $state([]);
  let slots = $state({});      // spool -> slot in the AMS
  let loaded = $state(false);
  let editing = $state(null);  // location in the dialog, {} = new
  let ordering = $state(false);
  let editor = $state();       // the window of a spool
  let msg = $state({ ok: true, text: '' });
  let marked = $state('');     // location from the address of a location tag
  let target = $state({});     // spool -> location chosen for storing ('' = suggestion)

  const load = followInventory(async () => {
    const [l, s, a] = await Promise.all([api('/api/locations'), fetchSpools(), api('/api/ams')]);
    if (l.ok) { locations = l.data.locations; setLight(l.data); }
    if (s.ok) spools = s.data.spools;
    if (a.ok) slots = slotMap(a.data);
    loaded = true;
    // Address from a location tag (…/#location=Regal%20A): highlight this location.
    const name = locationOf(location.hash);
    if (name === null) return s.data.generation;
    history.replaceState(null, '', '#storage');
    const hit = locations.find((x) => sameName(x.name, name));
    if (!hit) { msg = { ok: false, text: t('loc_unknown', { name }) }; return s.data.generation; }
    marked = hit.name;
    await tick();
    document.querySelector('.marked')?.scrollIntoView({ block: 'center' });
    return s.data.generation;
  });

  const active = $derived(spools.filter((s) => !s.archived));
  const tree = $derived(treeOf(locations));
  const leaves = $derived(leavesOf(locations));
  // Taken out of the AMS and not back yet; without a location and not in the AMS.
  const outList = $derived(active.filter((s) => whereIs(s, slots[s.id]).kind === 'out'));
  const noneList = $derived(active.filter((s) => whereIs(s, slots[s.id]).kind === 'none'));

  async function store(s) {
    const body = { id: s.id };
    if (target[s.id]) body.location = target[s.id];
    const r = await api('/api/spool/store', body);
    if (r.ok) {
      const p = r.data.place ? ` · ${t('loc_place_n', { n: placeText(r.data) })}` : '';
      msg = { ok: true, text: t('loc_stored_to', { id: s.id, loc: r.data.location }) + p };
      load();
    } else {
      msg = { ok: false, text: r.data.error === 'no_place' ? t(isStock(s) ? 'loc_stock_no_room' : 'loc_no_place', { n: countOf(s) }) : t(r.data.error || 'failed') };
    }
  }

  async function point(what) {
    const e = await show(what);
    msg = { ok: !e, text: e };
  }

  // "1 place free: no. 2": how many and which ones in one text; without the numbers while all are free.
  function occupancy(l, free) {
    if (!l.places) return t('loc_unnumbered');
    if (!free.length) return t('loc_full');
    const n = free.length === 1 ? t('loc_free_one') : t('loc_free_n', { n: free.length });
    if (free.length === l.places) return n;
    return t('loc_free_at', { free: n, list: ranges(free.slice(0, 40)) + (free.length > 40 ? ' …' : '') });
  }

  // What lies in a location with others in it: "151 spools · 3 places free".
  function sum(node) {
    const below = (n) => (n.kids.length ? n.kids.flatMap(below) : [n.l]);
    const all = below(node), numbered = all.filter((l) => l.places > 0);
    const n = all.reduce((a, l) => a + (l.count || 0), 0), free = numbered.reduce((a, l) => a + freePlaces(l, spools).length, 0);
    return (n === 1 ? t('loc_spools_one') : t('loc_spools_n', { n }))
      + (numbered.length ? ` · ${free === 0 ? t('loc_full') : free === 1 ? t('loc_free_one') : t('loc_free_n', { n: free })}` : '');
  }
  // The kind next to a name that does not say it anyway
  const kindOf = (l, name) => (l.kind && !name.toLowerCase().includes(t('loc_kind_' + l.kind).toLowerCase()) ? t('loc_kind_' + l.kind) : '');
  const below = { room: 'shelf', shelf: 'level' };

  const describe = (s) => (isStock(s) ? `${s.count} × ` : '') + [s.material, s.subtype, s.brand, s.color_name].filter(Boolean).join(' · ');

  onMount(watchNfc);   // for "use scanned tag" in the dialog
</script>

{#snippet place(node)}
  {#if node.kids.length}{@render group(node)}{:else}{@render card(node.l, spoolsAt(spools, node.l.name), freePlaces(node.l, spools))}{/if}
{/snippet}

{#snippet group(node)}
  {const l = $derived(node.l)}
  {const name = $derived(shortName(l.name, l.parent))}
  {const columns = $derived(columnsOf(node))}
  <div class={['branch', !l.parent && 'top', marked === l.name && 'marked']} role="group" aria-label={l.name}>
    <div class="loc-head">
      <h3 title={l.name}>{name}{#if kindOf(l, name)}<span class="badge gap">{kindOf(l, name)}</span>{/if}<span class="hint gap">{sum(node)}</span></h3>
      <span class="acts">
        <button class="small sec icon" title={t('loc_new_in', { name: l.name })} aria-label={t('loc_new_in', { name: l.name })} onclick={() => (editing = { parent: l.name, kind: below[l.kind] })}>
          <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" aria-hidden="true"><path d="M8 3v10M3 8h10"/></svg></button>
        <button class="small sec icon" title={t('edit')} aria-label={`${t('edit')}: ${l.name}`} onclick={() => (editing = l)}><Pencil /></button>
      </span>
    </div>
    <div class={['loc-grid', columns && 'fixed']} style:--columns={columns || null}>
      {#each node.kids as kid (kid.l.name)}{@render place(kid)}{/each}
    </div>
  </div>
{/snippet}

{#snippet card(l, here, free)}
  <div class={['loc', marked === l.name && 'marked']}>
    <div class="loc-head">
      <h3 title={l.name}>{shortName(l.name, l.parent)}{#if l.tag}<span class="badge gap" title={l.tag}>NFC</span>{/if}{#if l.dry}<span class="badge acc gap" title={t('loc_dry_hint')}>{t('loc_dry_badge')}</span>{/if}</h3>
      <span class="acts">
        {#if light.on && l.led_count > 0}<button class="small sec icon" title={t('light_show')} aria-label={`${t('light_show')}: ${l.name}`} onclick={() => point({ location: l.name })}><Bulb /></button>{/if}
        <button class="small sec icon" title={t('edit')} aria-label={`${t('edit')}: ${l.name}`} onclick={() => (editing = l)}><Pencil /></button>
      </span>
    </div>
    <div class="hint">{l.count === 1 ? t('loc_spools_one') : t('loc_spools_n', { n: l.count })} · {occupancy(l, free)}</div>
    {#if l.places > 0}
      <div class="bar" title={`${l.places - l.free} / ${l.places}`}><span style="width:{Math.min(100, ((l.places - l.free) / l.places) * 100)}%"></span></div>
    {/if}
    {#if here.length}
      <ul class="loc-list">
        {#each here as s (s.id)}
          <li>
            {#if l.places > 0}<span class={['place', here.some((x) => isStock(x) && x.place > 0) && 'wide']}>{placeText(s) || '–'}</span>{/if}
            <Swatches spool={s} />
            <a href={'#spool=' + s.id} title={t('slot_edit')} onclick={(e) => editor.open(e, s)}>#{s.id}</a>
            <span class="what">{describe(s)}</span>
            {#if slots[s.id]}<span class="badge gap">{slots[s.id]}</span>
            {:else if s.out}<span class="badge warn gap">{t('loc_out_badge')}</span>
            {:else if light.on && l.led_count > 0 && l.places > 0}<button class="small sec icon" title={t('light_show')} aria-label={`${t('light_show')}: #${s.id}`} onclick={() => point({ spool: s.id })}><Bulb /></button>{/if}
          </li>
        {/each}
      </ul>
    {/if}
  </div>
{/snippet}

<section>
  <div class="row" style="margin-top:0;justify-content:space-between">
    <h2 style="margin:0">{t('loc_title')}</h2>
    <span class="acts">
      {#if locations.length > 1}<button class="sec" onclick={() => (ordering = true)}>{t('loc_order')}</button>{/if}
      <button onclick={() => (editing = {})}>{t('loc_new')}</button>
    </span>
  </div>
  {#if msg.text}<div class={['msg', msg.ok ? 'ok' : 'err']}>{msg.text}</div>{/if}
  {#if loaded && locations.length === 0}
    <p class="hint">{t('loc_none')}</p>
  {/if}
  <div class="loc-grid">
    {#each tree as node (node.l.name)}{@render place(node)}{/each}
  </div>
</section>

{#if outList.length || noneList.length}
  <section>
    {#each [{ key: 'loc_out_title', hint: 'loc_out_hint', list: outList }, { key: 'loc_nowhere_title', hint: 'loc_nowhere_hint', list: noneList }] as g (g.key)}
      {#if g.list.length}
        <h2>{t(g.key)}</h2>
        <p class="hint" style="margin-top:0">{t(g.hint)}</p>
        <ul class="loc-list todo">
          {#each g.list as s (s.id)}
            <li>
              <Swatches spool={s} />
              <a href={'#spool=' + s.id} title={t('slot_edit')} onclick={(e) => editor.open(e, s)}>#{s.id}</a>
              <span class="what">{describe(s)}{#if s.location}<span class="hint gap">→ {s.location}{s.place ? ` · ${placeText(s)}` : ''}</span>{/if}</span>
              {#if locations.length}
                <select style="width:auto" bind:value={target[s.id]} aria-label={t('loc_target')}>
                  <option value="">{t('loc_suggested')}</option>
                  {#each leaves as l (l.name)}<option value={l.name}>{l.name}</option>{/each}
                </select>
                <button class="small" onclick={() => store(s)}>{t('loc_store')}</button>
              {/if}
            </li>
          {/each}
        </ul>
      {/if}
    {/each}
  </section>
{/if}

{#if editing}
  <LocationDialog loc={editing} {locations} count={editing.count || 0}
    onsaved={() => { editing = null; msg = { ok: true, text: '' }; load(); }} onclose={() => (editing = null)} />
{/if}

<SpoolEditor bind:this={editor} {spools} onchanged={load} onmsg={(m) => (msg = { ok: m.kind !== 'err', text: m.text })} />

{#if ordering}
  <OrderDialog {locations}
    onsaved={() => { ordering = false; msg = { ok: true, text: '' }; load(); }} onclose={() => (ordering = false)} />
{/if}

<style>
  .acts { display: flex; gap: 6px; align-items: center; }
  .loc-list button.icon { padding: 2px 4px; }
  .marked { border-color: var(--acc); box-shadow: 0 0 0 1px var(--acc); }
  .loc-grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(320px, 1fr)); gap: 12px; margin-top: 12px; }
  /* As many next to each other as on the shelf, however wide the page is. On a phone below each other. */
  .loc-grid.fixed { grid-template-columns: repeat(var(--columns), minmax(0, 1fr)); }
  @container (max-width: 640px) { .loc-grid.fixed { grid-template-columns: minmax(0, 1fr); } }
  .branch { container-type: inline-size; grid-column: 1 / -1; }
  .fixed > .branch { grid-column: auto; }
  .branch > .loc-grid { margin-top: 6px; }
  .branch.top { border-top: 1px solid var(--line); padding-top: 10px; }
  .branch.top > .loc-head h3 { font-size: 17px; }
  .branch.marked { border-radius: 8px; outline: 1px solid var(--acc); outline-offset: 6px; }
  .branch h3 .hint { font-weight: 400; }
  .loc { border: 1px solid var(--line); border-radius: 8px; padding: 10px 12px; display: grid; gap: 6px; align-content: start; background: var(--tint); }
  /* A long name wraps, the buttons stay at the top right. */
  .loc-head { display: flex; gap: 8px; align-items: flex-start; justify-content: space-between; }
  .loc-head h3 { margin: 0; padding-top: 3px; min-width: 0; overflow-wrap: anywhere; }
  .loc-head .acts { flex: none; }
  .loc-head button.icon { padding: 5px; }
  .bar { height: 6px; border-radius: 3px; background: var(--line); overflow: hidden; }
  .bar span { display: block; height: 100%; background: var(--acc); border-radius: 3px; }
  .loc-list { list-style: none; margin: 0; padding: 0; display: grid; }
  .loc-list li { display: flex; align-items: center; gap: 6px; flex-wrap: wrap; font-size: 14px; padding: 4px 2px; border-top: 1px solid color-mix(in srgb, var(--line) 50%, transparent); }
  .loc-list li:first-child { border-top: 0; }
  .loc-list li:hover { background: var(--tint); }
  .loc-list a { text-decoration: none; font-variant-numeric: tabular-nums; }
  .loc-list a:hover { text-decoration: underline; }
  .todo { max-width: 820px; margin-bottom: 16px; }
  .todo li { padding: 6px 2px; }
  .todo select { padding: 4px 6px; font-size: 13px; }
  .place { min-width: 2.2em; text-align: right; color: var(--dim); font-variant-numeric: tabular-nums; }
  .place.wide { min-width: 3.2em; }
  .what { flex: 1; min-width: 120px; }
</style>
