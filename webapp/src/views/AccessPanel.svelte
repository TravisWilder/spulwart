<script>
  // API: keys for other programs (web_access.cpp).
  import { onMount } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  let keys = $state(null);
  let max = $state(8);
  let needPassword = $state(false);
  let name = $state('');
  let write = $state(false);
  let password = $state('');
  let fresh = $state(null);      // { name, key }: the new key, visible only now
  let copied = $state(false);
  let busy = $state(false);
  let error = $state('');

  const day = (s) => new Date(s * 1000).toISOString().slice(0, 10);

  const details = (k) => [t(k.write ? 'key_rw' : 'key_ro'), k.created && t('key_since', { date: day(k.created) }),
    k.last_used ? t('key_used', { date: day(k.last_used) }) : t('key_unused')].filter(Boolean).join(' · ');

  async function load() {
    const k = await api('/api/keys');
    if (k.ok) ({ keys, max, need_password: needPassword } = k.data);
  }

  async function create(e) {
    e.preventDefault();
    busy = true;
    const body = { name: name.trim(), write };
    if (needPassword) body.password = password;
    const r = await api('/api/keys', body);
    busy = false;
    password = '';
    copied = false;
    if (r.ok) {
      fresh = { name: body.name, key: r.data.key };
      name = '';
      write = false;
      error = '';
    } else {
      error = t(r.data.error || 'failed');
    }
    await load();
  }

  async function remove(k) {
    if (!confirm(t('key_delete_confirm', { name: k.name }))) return;
    const r = await api('/api/keys/delete', { id: k.id });
    error = r.ok ? '' : t(r.data.error || 'failed');
    if (fresh?.name === k.name) fresh = null;
    await load();
  }

  // Without HTTPS the browser does not allow clipboard access: select the text instead.
  let keyField = $state();
  async function copy() {
    try {
      await navigator.clipboard.writeText(fresh.key);
      copied = true;
    } catch {
      keyField.select();
    }
  }

  onMount(load);
</script>

<section>
  <h2>{t('part_keys')}</h2>
  <div class="group first">
    <div class="group-head">
      <h3>{t('keys')}</h3>
      <p class="hint">{t('keys_desc')}</p>
      <p class="hint"><a href="/api/openapi.json" target="_blank" rel="noreferrer">{t('keys_doc')}</a></p>
    </div>
    <div class="fields">
      {#if fresh}
        <div class="callout ok wide">
          <div>{t('key_fresh', { name: fresh.name })}</div>
          <div class="row">
            <input class="key" readonly data-private aria-label={t('key_new')} value={fresh.key} bind:this={keyField} onfocus={(e) => e.currentTarget.select()}>
            <button type="button" class="small" onclick={copy}>{t(copied ? 'copied' : 'copy')}</button>
          </div>
        </div>
      {/if}
      {#if keys?.length}
        <ul class="keys wide">
          {#each keys as k (k.id)}
            <li>
              <span class="n">{k.name}</span>
              <span class="hint">{details(k)}</span>
              <button type="button" class="small sec" onclick={() => remove(k)}>{t('delete')}</button>
            </li>
          {/each}
        </ul>
      {:else if keys}
        <p class="hint wide">{t('keys_none')}</p>
      {/if}
      {#if keys && keys.length < max}
        <form class="wide new" onsubmit={create}>
          <div>
            <label for="key_name">{t('key_name_label')}</label>
            <input id="key_name" maxlength="24" autocomplete="off" bind:value={name}>
          </div>
          {#if needPassword}
            <div>
              <label for="key_password">{t('key_password')}</label>
              <input id="key_password" type="password" maxlength="64" autocomplete="current-password" bind:value={password}>
            </div>
          {/if}
          <label class="check"><input type="checkbox" bind:checked={write}> {t('key_write')}</label>
          <button type="submit" disabled={busy || !name.trim() || (needPassword && !password)}>{t('key_create')}</button>
        </form>
      {/if}
      {#if error}<div class="msg err wide" role="alert">{error}</div>{/if}
    </div>
  </div>
</section>

<style>
  .row { display: flex; gap: 8px; margin-top: 8px; }
  .key { flex: 1; min-width: 0; font-family: ui-monospace, monospace; font-size: 13px; }
  .keys { list-style: none; margin: 0; padding: 0; }
  .keys li { display: flex; flex-wrap: wrap; align-items: center; gap: 4px 12px; padding: 8px 0; border-bottom: 1px solid var(--line); }
  .keys .n { font-weight: 600; overflow-wrap: anywhere; }
  .keys button { margin-left: auto; }
  .new { display: flex; flex-wrap: wrap; align-items: end; gap: 10px 14px; }
  .new > div { flex: 1 1 180px; }
  .new .check { flex: 1 1 100%; }
</style>
