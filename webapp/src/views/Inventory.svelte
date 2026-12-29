<script>
  import { onMount } from 'svelte';
  import { api, today } from '../lib/api.svelte.js';
  import { fetchSpools, followInventory } from '../lib/live.svelte.js';
  import { t, fmt, ui } from '../lib/i18n.svelte.js';
  import SpoolDialog from './SpoolDialog.svelte';
  import { removeSpool } from '../lib/remove.js';
  import LabelDialog from './LabelDialog.svelte';
  import AmsPanel from './AmsPanel.svelte';
  import Swatches from './Swatches.svelte';
  import { nfc, watchNfc } from '../lib/nfc.svelte.js';
  import { whereIs } from '../lib/storage.js';
  import { canShow, setLight, show } from '../lib/light.svelte.js';
  import Bulb from './Bulb.svelte';
  import Pencil from './Pencil.svelte';
  import { dryState, dryText } from '../lib/care.js';
  import { parseFilter } from '../lib/filter.js';
  import { COLUMNS, sortSpools } from '../lib/columns.js';
  import { pageOf, SIZES } from '../lib/pages.js';
  import { filterOf } from '../lib/route.js';
  import { money, views, loadViews, saveViews, MAX_VIEWS } from '../lib/views.svelte.js';
  import { editedInSlot } from '../lib/slots.js';
  import { allTags, fillGroups, isStock, placeText, toCsv, spoolFromTag, MAX_TAGS } from '../lib/spools.js';

  let spools = $state([]);
  let loaded = $state(false);
  let query = $state('');
  let material = $state('');
  let showArchived = $state(false);
  let sort = $state({ key: 'id', dir: 1 });
  let editing = $state(null);   // spool in the dialog, {} = new
  let error = $state('');
  let slots = $state({});   // spool -> slot (from AmsPanel)
  let slotKeys = $state({});   // spool -> identifier of the slot

  const load = followInventory(async () => {
    const r = await fetchSpools();
    if (r.ok) spools = r.data.spools;
    loaded = true;
    // Address from a spool tag (…/#spool=17): open this spool.
    const m = location.hash.match(/^#spool=(\d+)$/);
    if (m) {
      history.replaceState(null, '', '#inventory');
      const s = spools.find((x) => x.id === Number(m[1]));
      if (s) editing = s; else error = t('not_found');
    }
    return r.data.generation;
  });

  // Weighed spools without an empty weight that the user's other spools of the brand know by now.
  // "Not now" is remembered in this browser, until the brand has a different value.
  const NO = 'empty_no';
  const refused = () => { try { return JSON.parse(localStorage.getItem(NO)) || []; } catch { return []; } };
  let noFill = $state(refused());
  const fillable = $derived(fillGroups(spools).filter((g) => !noFill.includes(g.key)));
  let fillMsg = $state({ ok: true, text: '' });
  async function fillEmpty(g) {
    const r = await api('/api/spool/fill_empty', { id: g.from });
    fillMsg = r.ok ? { ok: true, text: t(r.data.count === 1 ? 'fill_done_one' : 'fill_done', { n: r.data.count }) } : { ok: false, text: t(r.data.error || 'failed') };
    await load();
  }
  function refuseFill(g) {
    noFill = [...noFill, g.key].slice(-40);
    try { localStorage.setItem(NO, JSON.stringify(noFill)); } catch { /* private window: until the page is closed */ }
  }

  // Shelf light: light up the spool's place.
  async function point(s) { error = await show({ spool: s.id }); }

  // Buttons above the list: every material that is in it, with the number of rows. The chosen one stays even without any.
  const materials = $derived.by(() => {
    const n = new Map(material ? [[material, 0]] : []);
    for (const s of spools) if (showArchived || !s.archived) n.set(s.material, (n.get(s.material) ?? 0) + 1);
    return [...n].sort(([a], [b]) => a.localeCompare(b));
  });

  const filter = $derived(parseFilter(query));
  const ctx = $derived({ slots, low: views.low, care: views.care });
  const shown = $derived(sortSpools(
    spools.filter((s) => (showArchived || !s.archived) && (!material || s.material === material) && filter.test(s, ctx)), sort, slots));

  // Pages: only for looking at the list. Search, filters, sorting, labels and the table to download take all of it.
  const SIZE = 'inv_page';
  const stored = () => { try { return Number(localStorage.getItem(SIZE) ?? SIZES[0]); } catch { return SIZES[0]; } };
  let size = $state(SIZES.includes(stored()) ? stored() : SIZES[0]);
  let wanted = $state(1);
  const part = $derived(pageOf(shown, wanted, size));
  let top = $state();
  $effect(() => { void [query, material, showArchived, sort, size]; wanted = 1; });
  function turn(to) {
    wanted = to;
    if (top?.getBoundingClientRect().top < 110) top.scrollIntoView();   // the header of the page stays above it (.count)
  }
  function resize(n) {
    size = n;
    try { localStorage.setItem(SIZE, String(n)); } catch { /* private window: until the page is closed */ }
  }

  // Saved views: filter, sort order and "Show used up" under one name.
  const current = $derived(views.list.find((v) => v.q === query.trim() && v.archived === showArchived && v.sort.key === sort.key && v.sort.dir === sort.dir && !material));
  function useView(v) {
    query = v.q;
    showArchived = v.archived;
    sort = { ...v.sort };
    material = '';
  }
  async function store(change) {
    const r = await saveViews(change);
    error = r.ok ? '' : t(r.data.error || 'failed');
  }
  function addView() {
    const name = (prompt(t('view_name')) ?? '').trim().slice(0, 40);
    if (!name) return;
    const q = [query.trim(), material && `material="${material}"`].filter(Boolean).join(' ');
    const view = { name, q, archived: showArchived, sort: { ...sort } };
    const add = (v) => ({ list: [...v.list.filter((x) => x.name !== name), view] });
    if (add(views).list.length > MAX_VIEWS) { error = t('view_full', { n: MAX_VIEWS }); return; }
    query = q;
    material = '';
    store(add);
  }
  function dropView(v) {
    if (confirm(t('view_delete', { name: v.name }))) store((cur) => ({ list: cur.list.filter((x) => x.name !== v.name) }));
  }
  let columnsOpen = $state(false);
  let labels = $state(false);   // label dialog
  function toggleColumn(k) {
    store((v) => ({ columns: Object.keys(COLUMNS).filter((c) => (c === k) !== v.columns.includes(c)) }));
  }
  const day = (unix) => new Date(unix * 1000).toLocaleDateString(ui.lang, { day: '2-digit', month: '2-digit', year: 'numeric' });
  function cell(c, s) {
    const v = c.value(s, slots);
    if (v === null || v === undefined || v === '') return '';
    if (c.date) return day(v);
    if (c.money) return money(v);
    return typeof v === 'number' ? fmt(v, c.digits ?? 0) + (c.unit ?? '') : v;
  }

  function sortBy(key) {
    sort = sort.key === key ? { key, dir: -sort.dir } : { key, dir: 1 };
  }
  const arrow = (key) => (sort.key === key ? (sort.dir > 0 ? ' ▲' : ' ▼') : '');

  let printerMsg = $state({ kind: '', text: '' });   // what happened at the printer if the spool is in a slot
  function saved({ printer, ...s }) {
    printerMsg = editedInSlot(printer, slots[s.id] ?? '');
    const i = spools.findIndex((x) => x.id === s.id);
    if (i >= 0) spools[i] = s; else spools.push(s);
    editing = null;
  }

  async function duplicate(s) {
    const r = await api('/api/spool/duplicate', { id: s.id });
    if (r.ok) { spools.push(r.data); editing = r.data; error = ''; }
    else error = t(r.data.error || 'failed');
  }

  // Split one spool off the stock and open it right away (tag, location). It exists from then on, also if its dialog
  // is cancelled: so ask first.
  async function split(s) {
    if (!confirm(t('confirm_split', { id: s.id, n: s.count - 1 }))) return;
    const r = await api('/api/spool/split', { id: s.id });
    if (!r.ok) { error = t(r.data.error || 'failed'); return; }
    error = '';
    await load();
    editing = spools.find((x) => x.id === r.data.id) ?? r.data;
  }

  function removed(s) {
    spools = spools.filter((x) => x.id !== s.id);
    editing = null;
    error = '';
  }
  async function remove(s) {
    const r = await removeSpool(s);
    if (r?.ok) removed(s);
    else if (r) error = t(r.data.error || 'failed');
  }

  // Download the list as shown (filtered and sorted) as a table.
  function exportCsv() {
    const csv = toCsv(shown, { title: t, slots, comma: ui.lang === 'de' });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([csv], { type: 'text/csv;charset=utf-8' }));
    a.download = `spulwart-${today()}.csv`;
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
  }

  // Enter the scanned tag on a spool: as an additional one while there is room.
  function withTag(s, uid) {
    const has = allTags(s);
    if (!has.length || has.length >= MAX_TAGS) return { ...s, tag: uid, stored_tags: has };
    return { ...s, tags: [...(s.tags ?? []), uid], stored_tags: has };
  }

  const grams = (g) => (g >= 0 ? `${g} g` : '–');
  const about = (s) => (s.empty_est && s.gross_g >= 0 && s.remaining_g >= 0 ? '≈ ' : '');   // the empty weight is an estimate
  // Remaining weight relative to the label weight, for the narrow bar; limit as in the overview.
  const fill = (s) => (s.label_g > 0 && s.remaining_g >= 0 ? Math.min(100, (s.remaining_g / s.label_g) * 100) : null);

  // What is on an unknown tag, as a short line.
  function tagText(n) {
    if (n.material) return [n.material, n.subtype, n.brand].filter(Boolean).join(' ');
    return n.url || '';
  }

  // Tag newly placed on the reader: note above the table (known: open, otherwise create).
  let seenScans = null;
  let scanned = $state(null);
  // Unknown when it was scanned, but meanwhile it was given to a spool, for example at the display.
  const scannedSpool = $derived(scanned && (scanned.spool ?? spools.find((s) => allTags(s).includes(scanned.uid)) ?? null));
  $effect(() => {
    const d = nfc.data;
    if (!d) return;
    if (seenScans === null) { seenScans = d.scans; return; }
    if (d.scans !== seenScans) {
      seenScans = d.scans;
      scanned = { uid: d.uid, kind: d.kind, spool: d.spool, location: d.location, ndef: d.ndef || {} };
    }
  });

  onMount(() => {
    const q = filterOf(location.hash);   // link from the overview
    if (q !== null) {
      query = q;
      history.replaceState(null, '', '#inventory');
    }
    loadViews();
    api('/api/locations').then((r) => { if (r.ok) setLight(r.data); });
    return watchNfc();
  });
</script>

{#snippet dryBadge(s)}
  {const state = $derived(views.columns.includes('dried') ? '' : dryState(s, views.care))}
  {#if state === 'soon' || state === 'due'}<span class={['badge gap', state === 'due' ? 'bad' : 'warn']} title={dryText(s, t)}>{t('care_badge')}</span>{/if}
{/snippet}

{#snippet shelf(s)}{s.location}{#if s.place}<span class="hint">{' · '}{placeText(s)}</span>{/if}{/snippet}

<AmsPanel {spools} onslots={(m, keys) => { slots = m; slotKeys = keys; }} onchanged={load} onedit={(s) => (editing = s)} />

<section>
  <h2>{t('inventory')}</h2>
  <div class="row" style="margin-top:0">
    <input style="flex:3;min-width:200px" type="search" placeholder={t('search')} bind:value={query}>
    <label class="check"><input type="checkbox" bind:checked={showArchived}> {t('show_archived')}</label>
    <button onclick={() => (editing = {})}>{t('new_spool')}</button>
  </div>
  {#if materials.length > 1}
    <div class="materials" role="group" aria-label={t('material')}>
      <button class={['small', material && 'sec']} aria-pressed={!material} onclick={() => (material = '')}>{t('all_materials')}</button>
      {#each materials as [m, n] (m)}
        <button class={['small', m !== material && 'sec']} aria-pressed={m === material} onclick={() => (material = m === material ? '' : m)}>{m} <span class="n">{n}</span></button>
      {/each}
    </div>
  {/if}
  <div class="views">
    {#each views.list as v (v.name)}
      <span class={['view', current?.name === v.name && 'on']}>
        <button class="small sec" onclick={() => useView(v)} title={v.q}>{v.name}</button>
        {#if current?.name === v.name}<button class="small sec x" title={t('view_delete', { name: v.name })} aria-label={t('view_delete', { name: v.name })} onclick={() => dropView(v)}>×</button>{/if}
      </span>
    {/each}
    {#if !current && (query.trim() || material || showArchived)}<button class="small sec" onclick={addView}>{t('view_save')}</button>{/if}
    <details class="menu" ontoggle={(e) => (columnsOpen = e.currentTarget.open)}>
      <summary>{t('columns')}</summary>
      {#if columnsOpen}
        <div class="pop">
          {#each Object.entries(COLUMNS) as [k, c] (k)}
            <label class="check"><input type="checkbox" checked={views.columns.includes(k)} onchange={() => toggleColumn(k)}> {t(c.title)}</label>
          {/each}
        </div>
      {/if}
    </details>
    <details class="menu">
      <summary>{t('flt_help')}</summary>
      <div class="pop help">
        {#each ['flt_h1', 'flt_h2', 'flt_h3', 'flt_h4', 'flt_h5', 'flt_h6'] as k (k)}
          {const [ex, text] = $derived(t(k).split(' = '))}
          <code>{ex}</code><span>{text}</span>
        {/each}
        <p class="hint">{t('flt_fields')}</p>
      </div>
    </details>
  </div>
  {#each filter.errors as e, i (i)}<div class="hint flt-err">{t(e.key, { w: e.word })}</div>{/each}
  {#if error}<div class="msg err">{error}</div>{/if}
  {#if printerMsg.text}<div class={['msg', printerMsg.kind]} role="status">{printerMsg.text}</div>{/if}
  {#if scanned}
    <div class="callout ok row scan">
      {#if scanned.location}
        <span>{t('loc_tag_seen', { name: scanned.location })}</span>
        <a class="small" href="#storage" onclick={() => (scanned = null)}>{t('loc_open')}</a>
      {:else if scannedSpool}
        <span>{t('tag_seen_known', { id: scannedSpool.id })}: {scannedSpool.material} {scannedSpool.brand} {scannedSpool.color_name}</span>
        <button class="small" onclick={() => { editing = spools.find((x) => x.id === scannedSpool.id) || scannedSpool; scanned = null; }}>{t('edit')}</button>
      {:else}
        <span>{t('tag_seen_unknown', { uid: scanned.uid, kind: scanned.kind })}</span>
        {#if tagText(scanned.ndef)}
          <span>{t('tag_content')}:
            <Swatches spool={scanned.ndef} />
            {tagText(scanned.ndef)}</span>
        {:else if scanned.ndef.format === 'no_key'}
          <span class="hint">{t('tag_no_key')} <a href="#settings/printer/all">{t('tag_key_link')}</a></span>
        {:else if scanned.ndef.format === 'locked'}
          <span class="hint">{t('tag_locked')}</span>
        {/if}
        {#if scanned.ndef.spool_known}
          <span class="hint">{t('tag_belongs', { id: scanned.ndef.spool_id })}</span>
          <button class="small" onclick={() => { const s = spools.find((x) => x.id === scanned.ndef.spool_id); if (s) editing = withTag(s, scanned.uid); scanned = null; }}>{t('link_tag', { id: scanned.ndef.spool_id })}</button>
        {/if}
        {#if scanned.ndef.material}
          <button class="small" onclick={() => { editing = spoolFromTag(scanned.uid, scanned.ndef); scanned = null; }}>{t('new_from_tag')}</button>
        {:else}
          <button class="small" onclick={() => { editing = { tag: scanned.uid }; scanned = null; }}>{t('new_with_tag')}</button>
        {/if}
        <span class="hint">{t('tag_assign_hint')}</span>
      {/if}
      <button class="small sec" onclick={() => (scanned = null)}>{t('close')}</button>
    </div>
  {/if}

  {#each fillable as g (g.key)}
    <div class="callout row fill">
      <span>{t(g.ids.length === 1 ? 'fill_one' : 'fill_n', { b: g.brand, l: g.label, n: g.ids.length, ids: g.ids.slice(0, 8).map((x) => '#' + x).join(', ') })}{' '}{t(g.estimated ? 'fill_like_est' : 'fill_like', { g: g.grams })}</span>
      <button class="small" onclick={() => fillEmpty(g)}>{t('fill_do', { g: g.grams })}</button>
      <button class="small sec" onclick={() => refuseFill(g)}>{t('fill_no')}</button>
    </div>
  {/each}
  {#if fillMsg.text}<div class={['msg', fillMsg.ok ? 'ok' : 'err']} role="status">{fillMsg.text}</div>{/if}

  {#if loaded && spools.length === 0}
    <p class="hint">{t('no_spools')}</p>
  {:else if loaded}
    <div class="hint count" bind:this={top}><span>{t('count', { n: shown.length, t: spools.length })}</span>
      <span class="tools"><button class="small sec" onclick={() => (labels = true)} disabled={!shown.length} title={t('label_button_hint')}>{t('labels')}</button>
      <button class="small sec" onclick={exportCsv} disabled={!shown.length} title={t('csv_hint')}>{t('csv_export')}</button></span></div>
    <div class="table-wrap">
      <table class="inv">
        <thead>
          <tr>
            <th class="num" onclick={() => sortBy('id')}>{t('col_id')}{arrow('id')}</th>
            {#each views.columns as k (k)}
              {const c = $derived(COLUMNS[k])}
              <th class={{ num: c.num }} onclick={c.value ? () => sortBy(k) : undefined}>{t(c.title)}{arrow(k)}</th>
            {/each}
            <th></th>
          </tr>
        </thead>
        <tbody>
          {#each part.rows as s (s.id)}
            <tr class={{ archived: s.archived }} ondblclick={() => (editing = s)}>
              <td class="num id">{s.id}</td>
              {#each views.columns as k (k)}
                {const c = $derived(COLUMNS[k])}
                {#if k === 'color'}
                  <td><Swatches spool={s} /></td>
                {:else if k === 'material'}
                  <td>{#if isStock(s)}<b class="stock">{s.count} ×</b>{' '}{/if}{s.material}{#if s.subtype}<span class="hint gap">{s.subtype}</span>{/if}{#if s.tag}<span class="badge gap" title={allTags(s).join(', ')}>NFC{s.tags?.length ? ` ×${allTags(s).length}` : ''}</span>{/if}{#if slots[s.id] && !views.columns.includes('location')}<span class="badge gap">{slots[s.id]}</span>{/if}{@render dryBadge(s)}</td>
                {:else if k === 'dried'}
                  <td class="num extra" data-label={t(c.title)}>{#if s.dried}<span class={['dry', dryState(s, views.care)]} title={dryText(s, t)}>{cell(c, s)}</span>{/if}</td>
                {:else if k === 'remaining_g'}
                  <td class="num rest">
                    {#if isStock(s)}<span class="hint">{t('stock_each')}</span>{' '}{/if}{about(s)}{grams(s.remaining_g)}{#if s.weigh_needed}<span class="badge warn gap" title={t('weigh_needed_hint')}>{t('weigh_badge')}</span>{/if}
                    {#if fill(s) !== null}<span class={['meter', s.remaining_g < views.low && 'low']} title={`${Math.round(fill(s))} %`}><span style="width:{fill(s)}%"></span></span>{/if}
                  </td>
                {:else if k === 'location'}
                  <td class="where">{#if slots[s.id]}<span class="badge" title={s.location ? `${t('col_location')}: ${[s.location, placeText(s)].filter(Boolean).join(' · ')}` : undefined}>{slots[s.id]}</span>{:else}{@render shelf(s)}{/if}{#if whereIs(s, slots[s.id]).kind === 'out'}<span class="badge warn gap" title={t('loc_out_hint')}>{t('loc_out_badge')}</span>{/if}</td>
                {:else if k === 'storage'}
                  <td class="extra" data-label={t(c.title)}>{@render shelf(s)}</td>
                {:else}
                  {const v = $derived(cell(c, s))}
                  <td class={{ num: c.num, extra: !['brand', 'color_name'].includes(k) }} data-label={t(c.title)}>{v}</td>
                {/if}
              {/each}
              <td class="actions">
                {#if canShow(s)}<button class="small sec icon" title={t('light_show')} aria-label={t('light_show')} onclick={() => point(s)}><Bulb /></button>{/if}
                {#if isStock(s)}<button class="small" title={t('split_hint')} onclick={() => split(s)}>{t('split')}</button>{/if}
                <button class="small sec icon" title={t('edit')} aria-label={t('edit')} onclick={() => (editing = s)}><Pencil /></button>
                <button class="small sec icon" title={t('duplicate')} aria-label={t('duplicate')} onclick={() => duplicate(s)}>
                  <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" aria-hidden="true"><rect x="5" y="5" width="8.5" height="8.5" rx="1.5"/><path d="M3 10.5V3.8C3 3.1 3.6 2.5 4.3 2.5H10.5"/></svg>
                </button>
                <button class="small sec icon danger-hover" title={t('delete')} aria-label={t('delete')} onclick={() => remove(s)}>
                  <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round" aria-hidden="true"><path d="M2.5 4.5h11M6.5 4.5V3h3v1.5M4 4.5l.7 8.4c.1.6.5 1.1 1.2 1.1h4.2c.7 0 1.1-.5 1.2-1.1l.7-8.4M6.7 7v4.5M9.3 7v4.5"/></svg>
                </button>
              </td>
            </tr>
          {/each}
        </tbody>
      </table>
    </div>
    {#if shown.length > SIZES[0]}
      <nav class="pager" aria-label={t('page_nav')}>
        {#if part.pages > 1}
          <button class="small sec" disabled={part.page === 1} onclick={() => turn(part.page - 1)}>{t('page_prev')}</button>
          <span role="status">{t('page_of', { p: part.page, n: part.pages })} <span class="hint">({part.first}–{part.last})</span></span>
          <button class="small sec" disabled={part.page === part.pages} onclick={() => turn(part.page + 1)}>{t('page_next')}</button>
        {/if}
        <label class="size">{t('page_size')}
          <select value={size} onchange={(e) => resize(Number(e.currentTarget.value))}>
            {#each SIZES as n (n)}<option value={n}>{n || t('page_all')}</option>{/each}
          </select></label>
      </nav>
    {/if}
  {:else}
    <p class="hint">{t('working')}</p>
  {/if}
</section>

{#if editing}
  <SpoolDialog spool={editing} {spools} slot={slotKeys[editing.id] ?? null} slotName={slots[editing.id] ?? ''} onsaved={saved} ondeleted={removed} onclose={() => (editing = null)} />
{/if}

{#if labels}<LabelDialog spools={shown} onclose={() => (labels = false)} />{/if}

<style>
  .tools { display: inline-flex; gap: 6px; }
  .pager { display: flex; flex-wrap: wrap; align-items: center; gap: 8px 12px; margin-top: 10px; font-size: 13px; }
  .size { display: inline-flex; align-items: center; gap: 6px; margin: 0 0 0 auto; }
  .size select { width: auto; padding-block: 4px; }
  .scan { margin-top: 10px; gap: 8px 12px; }
  .count { scroll-margin-top: 110px; margin: 10px 0 4px; display: flex; align-items: center; justify-content: space-between; gap: 10px; }
  td.rest .meter { width: 64px; margin-left: auto; }
  td.actions { width: 1%; }
  .views { display: flex; flex-wrap: wrap; align-items: center; gap: 6px 8px; margin-top: 8px; }
  .materials { display: flex; flex-wrap: wrap; gap: 6px; margin-top: 10px; }
  .materials .n { opacity: 0.65; margin-left: 2px; }
  .view { display: inline-flex; }
  .view.on button { border-color: var(--acc); }
  .view .x { margin-left: -1px; padding-inline: 8px; }
  .menu { position: relative; }
  .menu summary { cursor: pointer; font-size: 13px; color: var(--dim); padding: 4px 6px; }
  .pop { position: absolute; z-index: 5; top: 100%; left: 0; width: max-content; max-width: min(420px, 86vw); display: grid; gap: 4px; padding: 10px 14px; background: var(--card); border: 1px solid var(--line); border-radius: 8px; box-shadow: 0 8px 24px var(--shade); }
  .help { grid-template-columns: max-content 1fr; gap: 6px 14px; font-size: 13px; width: min(560px, 86vw); max-width: none; }
  .help .hint { grid-column: 1 / -1; margin: 4px 0 0; }
  .dry::before { content: ''; display: inline-block; width: 8px; height: 8px; border-radius: 50%; margin-right: 6px; background: var(--dim); }
  .dry.ok::before { background: var(--ok); }
  .dry.soon::before { background: var(--warn); }
  .dry.due::before { background: var(--bad); }
  .flt-err { color: var(--warn); margin-top: 6px; }
  @media (max-width: 700px) {
    td.extra { color: var(--dim); font-size: 13px; }
    td.extra:not(:empty)::before { content: attr(data-label) ': '; }
    .menu[open] { flex-basis: 100%; }
    .pop { position: static; width: auto; max-width: none; grid-template-columns: 1fr 1fr; box-shadow: none; }
    .help { grid-template-columns: 1fr; }
  }
</style>
