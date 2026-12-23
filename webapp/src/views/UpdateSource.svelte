<script>
  // Update over the network (web_update.cpp), from the built-in source (releases of the public
  // repository) or the user's own: check, view, install.
  import { onMount } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t, fmt } from '../lib/i18n.svelte.js';

  let st = $state(null);
  let url = $state('');
  let key = $state('');
  let editing = $state(false);
  let error = $state('');
  let started = $state(false);   // installation triggered: the device restarts afterwards
  const running = $derived(['checking', 'installing'].includes(st?.phase));

  async function load() {
    const r = await api('/api/update', undefined, { timeout: 4000 });
    if (!r.ok) return;
    st = r.data;
    if (!editing) url = st.url;
  }
  async function send(path, body = {}) {
    error = '';
    const r = await api(path, body);
    if (!r.ok) error = t(r.data.error || 'failed');
    await load();
    return r.ok;
  }
  async function save(e) {
    e.preventDefault();
    const body = { url: url.trim() };
    if (key.trim()) body.key = key.trim() + '\n';
    if (await send('/api/update/source', body)) { key = ''; editing = false; }
  }
  async function clear() {
    if (confirm(t('upd_back_confirm'))) { key = ''; editing = false; await send('/api/update/source', { url: '' }); }
  }
  async function setAuto(e) {
    await send('/api/update/auto', { on: e.currentTarget.checked });
  }
  async function install() {
    if (confirm(t('upd_install_confirm', { version: st.version }))) started = await send('/api/update/install');
  }
  // Public key as a file: only copy it into the field.
  async function pick(e) {
    const f = e.currentTarget.files?.[0];
    if (f) { key = await f.text(); editing = true; }
  }

  onMount(() => {
    load();
    return poll(async () => { if (running) await load(); }, 1000);
  });
</script>

<div class="group">
  <div class="group-head">
    <h3>{t('upd_net')}</h3>
    <p class="hint">{t('upd_net_desc')}</p>
  </div>
  <div class="fields">
    {#if st}
      {#if !editing}
        <div class="wide">{#if !st.url}{t('upd_builtin')}<br>{/if}<code class="url">{st.url || st.default_url}</code><br><span class="hint">{t('upd_key_id')}: <code>{st.key_id}</code></span></div>
        <label class="wide check"><input type="checkbox" checked={st.auto} onchange={setAuto}> {t('upd_auto')}</label>
        {#if st.phase === 'current'}<div class="wide">{t('upd_current', { version: st.version })}</div>
        {:else if st.phase === 'available'}
          <div class="callout ok wide">
            <b>{t('upd_available', { version: st.version })}</b> <span class="hint">({fmt(st.size / 1048576, 1)} MB)</span>
            {#if st.notes}<div class="notes">{st.notes}</div>{/if}
          </div>
        {:else if st.phase === 'installing'}
          <!-- Until the first bytes arrive there is nothing to count: say what is going on instead of 0 %. -->
          <div class="wide prog" role="status">
            {#if st.percent > 0}<progress value={st.percent} max="100" aria-label={t('upd_loading')}></progress><span>{st.percent} %</span>
            {:else}<span>{t('upd_connecting')}</span><progress aria-label={t('upd_connecting')}></progress>{/if}
          </div>
        {:else if st.phase === 'done' || started}<div class="msg ok wide">{t('update_done')}</div>
        {:else if st.phase === 'failed'}<div class="msg err wide" role="alert">{t(st.error)}</div>{/if}
        <div class="wide actions-row">
          {#if st.phase === 'available'}<button type="button" onclick={install}>{t('upd_install')}</button>{/if}
          <button type="button" class="sec" disabled={running || st.phase === 'done'} onclick={() => send('/api/update/check')}>{t(st.phase === 'checking' ? 'upd_checking' : 'upd_check')}</button>
          <button type="button" class="sec" disabled={running} onclick={() => (editing = true)}>{t(st.url ? 'upd_change' : 'upd_own')}</button>
        </div>
      {:else}
        <form class="wide" onsubmit={save}>
          <label for="upd_url">{t('upd_url_label')}</label>
          <input id="upd_url" type="url" maxlength="200" placeholder="https://…/update.json" autocomplete="off" bind:value={url} oninput={() => (editing = true)}>
          <label for="upd_key">{t('upd_key_label')}{#if st.url} ({t('upd_key_keep')}){/if}</label>
          <textarea id="upd_key" rows="4" spellcheck="false" placeholder="-----BEGIN PUBLIC KEY-----" bind:value={key} oninput={() => (editing = true)}></textarea>
          <input type="file" accept=".pem,.pub,.txt" aria-label={t('upd_key_file')} onchange={pick}>
          <div class="actions-row">
            <button type="submit" disabled={!url.trim() || (!st.url && !key.trim())}>{t('save')}</button>
            <button type="button" class="sec" onclick={() => { editing = false; key = ''; url = st.url; }}>{t('cancel')}</button>
            {#if st.url}<button type="button" class="sec" onclick={clear}>{t('upd_back')}</button>{/if}
          </div>
        </form>
      {/if}
    {/if}
    {#if error}<div class="msg err wide" role="alert">{error}</div>{/if}
  </div>
</div>

<style>
  .url { overflow-wrap: anywhere; }
  .notes { margin-top: 6px; white-space: pre-line; }
  form { display: grid; gap: 8px; }
  textarea { font-family: ui-monospace, monospace; font-size: 12px; width: 100%; }
  .prog { display: flex; align-items: center; gap: 10px; font-variant-numeric: tabular-nums; font-size: 13px; }
  .prog progress { flex: 1; accent-color: var(--acc); }
  .actions-row { display: flex; flex-wrap: wrap; gap: 8px; }
</style>
