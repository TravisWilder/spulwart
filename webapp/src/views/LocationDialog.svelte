<script>
  import { onMount, untrack } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { nfc, recentTag } from '../lib/nfc.svelte.js';
  import { light, show } from '../lib/light.svelte.js';
  import { blockEnd, isGroup, MAX_LEVELS, rowsOf, sameName, takesOthers, treeOf } from '../lib/storage.js';

  // loc: existing location; for a new one {} or { parent, kind }. locations: all of them. count: spools there (for the
  // confirmation before deleting)
  let { loc, locations, count = 0, onsaved, onclose } = $props();
  const l0 = untrack(() => loc);
  const isNew = !l0.name;
  const group = !isNew && untrack(() => isGroup(locations, l0.name));   // holds others, so no spools, places or tag of its own
  // It can be put into every location that takes others, except into itself and what lies in it.
  const parents = untrack(() => {
    const rows = rowsOf(treeOf(locations)), at = rows.findIndex((r) => sameName(r.name, l0.name));
    const end = at < 0 ? -1 : blockEnd(rows, at);
    const height = at < 0 ? 0 : Math.max(...rows.slice(at, end).map((r) => r.depth)) - rows[at].depth;
    return rows.filter((r, i) => (i < at || i >= end) && r.depth + height + 1 < MAX_LEVELS && takesOthers(locations, locations.find((l) => l.name === r.name)));
  });
  const prefix = (parent) => (parent ? parent + ' ' : '');
  let f = $state({ name: l0.name ?? prefix(l0.parent), parent: l0.parent ?? '', kind: l0.kind ?? '', columns: String(l0.columns ?? 0), places: String(l0.places ?? 0), tag: l0.tag ?? '',
    led_first: String(l0.led_first ?? 0), led_count: String(l0.led_count ?? 0), led_reverse: !!l0.led_reverse, dry: !!l0.dry });
  const num = (v) => { const n = parseInt(v); return isNaN(n) ? 0 : n; };
  let error = $state('');
  let dlg;

  // A new location usually is called like the one it is in, with something added.
  let above = l0.parent;
  function moved() {
    if (isNew && f.name.trim() === (above ?? '')) f.name = prefix(f.parent);
    above = f.parent;
  }

  const scannedTag = $derived.by(() => {
    const d = recentTag();
    return d && d.uid !== f.tag.trim().toLowerCase() ? d : null;
  });

  // Write the location's address to its (saved) tag if that tag is on the reader right now.
  const canWrite = $derived(!isNew && !!l0.tag && f.tag.trim().toLowerCase() === l0.tag && nfc.data?.present && nfc.data.uid === l0.tag && nfc.data.writable);
  let writeMsg = $state({ ok: true, text: '' });
  async function writeTag() {
    writeMsg = { ok: true, text: t('writing') };
    const r = await api('/api/nfc/write', { location: l0.name });
    writeMsg = r.ok ? { ok: true, text: t('loc_write_ok') } : { ok: false, text: t(r.data.error || 'failed') };
  }

  async function save(e) {
    e.preventDefault();
    const body = { name: f.name.trim(), parent: f.parent, kind: f.kind, columns: num(f.columns), places: num(f.places), tag: f.tag.trim().toLowerCase(),
      led_first: num(f.led_first), led_count: num(f.led_count), led_reverse: f.led_reverse, dry: f.dry };
    if (!isNew) body.old = l0.name;
    const r = await api('/api/location/save', body);
    if (r.ok) { onsaved(); return; }
    error = r.data.error === 'invalid_field' ? `${t('loc_' + r.data.field)}: ${t('err_' + r.data.reason)}`
                                             : t(r.data.error || 'failed');
  }

  // Light up the entered LEDs, even before saving.
  let ledMsg = $state('');
  let ledBusy = $state(false);
  async function testLeds() {
    ledBusy = true;
    ledMsg = await show({ first: num(f.led_first), count: num(f.led_count) });
    ledBusy = false;
  }

  async function remove() {
    if (!confirm(t(group ? 'loc_confirm_delete_group' : 'loc_confirm_delete', { name: l0.name, n: count }))) return;
    const r = await api('/api/location/delete', { name: l0.name });
    if (r.ok) onsaved(); else error = t(r.data.error || 'failed');
  }

  onMount(() => dlg.showModal());
</script>

<dialog bind:this={dlg} onclose={onclose} class="narrow">
  <form onsubmit={save}>
    <div class="dlg-head">
      <h2>{isNew ? t('loc_new') : l0.name}</h2>
      <button type="button" class="sec icon" title={t('close')} aria-label={t('close')} onclick={() => dlg.close()}>
        <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" aria-hidden="true"><path d="M4 4l8 8M12 4l-8 8"/></svg>
      </button>
    </div>
    <div class="dlg-body">
      <div class="form-grid">
        <div class="full"><label for="loc_name">{t('loc_name')} *</label><input id="loc_name" maxlength="31" required bind:value={f.name}></div>
        <div><label for="loc_parent">{t('loc_parent')}</label>
          <select id="loc_parent" bind:value={f.parent} onchange={moved}>
            <option value="">{t('loc_parent_none')}</option>
            {#each parents as p (p.name)}<option value={p.name}>{'\u00a0\u00a0\u00a0'.repeat(p.depth) + p.name}</option>{/each}
          </select></div>
        <div><label for="loc_kind">{t('loc_kind')}</label>
          <select id="loc_kind" bind:value={f.kind}>
            {#each ['', 'room', 'shelf', 'level'] as k (k)}<option value={k}>{t('loc_kind_' + (k || 'none'))}</option>{/each}
          </select></div>
        {#if group}
          <div><label for="loc_columns">{t('loc_columns')}</label>
            <select id="loc_columns" bind:value={f.columns}>
              {#each ['0', '1', '2', '3', '4', '5', '6'] as n (n)}<option value={n}>{n === '0' ? t('loc_columns_auto') : n}</option>{/each}
            </select></div>
        {:else}
          <div><label for="loc_places">{t('loc_places')}</label><input id="loc_places" type="number" min="0" max="999" bind:value={f.places}></div>
          <div><label for="loc_tag">{t('loc_tag')}</label><input id="loc_tag" maxlength="20" pattern="[0-9a-fA-F]*" bind:value={f.tag}></div>
        {/if}
      </div>
      <p class="hint">{t('loc_parent_hint')}</p>
      {#if group}
        <p class="hint">{t('loc_columns_hint')}</p>
      {:else}
      <p class="hint">{t('loc_places_hint')}</p>
      <label class="check"><input type="checkbox" bind:checked={f.dry}> {t('loc_dry')}</label>
      <p class="hint">{t('loc_dry_hint')}</p>
      {#if scannedTag}
        <div class="row">
          <button type="button" class="small" onclick={() => (f.tag = scannedTag.uid)}>{t('use_scanned_tag')}: {scannedTag.uid}</button>
          {#if scannedTag.spool}<span class="hint">{t('tag_other_spool', { id: scannedTag.spool.id })}</span>{/if}
        </div>
      {/if}
      <p class="hint">{t('loc_tag_hint')}</p>
      {#if canWrite}
        <div class="row" style="align-items:center"><button type="button" class="small" onclick={writeTag}>{t('write_tag')}</button><span class="hint">{t('loc_write_hint')}</span></div>
      {/if}
      {#if writeMsg.text}<div class={['msg', writeMsg.ok ? 'ok' : 'err']}>{writeMsg.text}</div>{/if}
      {#if light.on || l0.led_count}
        <div class="form-grid">
          <div><label for="led_first">{t('loc_led_first')}</label><input id="led_first" type="number" min="0" max="4095" bind:value={f.led_first}></div>
          <div><label for="led_count">{t('loc_led_count')}</label><input id="led_count" type="number" min="0" max="4096" bind:value={f.led_count}></div>
        </div>
        <label class="check"><input type="checkbox" bind:checked={f.led_reverse}> {t('loc_led_reverse')}</label>
        <p class="hint">{t('loc_led_hint')}</p>
        {#if light.on}
          <div class="row"><button type="button" class="small sec" disabled={ledBusy || num(f.led_count) < 1} onclick={testLeds}>{t('light_test')}</button>
            {#if ledMsg}<span class="msg err">{ledMsg}</span>{/if}</div>
        {/if}
      {/if}
      {/if}
    </div>
    <div class="dlg-foot">
      <button type="submit">{t('save')}</button>
      <button type="button" class="sec" onclick={() => dlg.close()}>{t('cancel')}</button>
      {#if error}<span class="msg err">{error}</span>{/if}
      {#if !isNew}<button type="button" class="danger" style="margin-left:auto" onclick={remove}>{t('delete')}</button>{/if}
    </div>
  </form>
</dialog>

<style>
  p.hint { margin: 8px 0 0; }
  .dlg-foot .msg { margin: 0; }
</style>
