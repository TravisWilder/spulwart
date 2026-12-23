<script>
  // Access: keys for other programs, and HTTPS (web_access.cpp).
  import { onMount } from 'svelte';
  import { api, session } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  let keys = $state(null);
  let max = $state(8);
  let needPassword = $state(false);
  let name = $state('');
  let write = $state(false);
  let password = $state('');
  let fresh = $state(null);      // { name, key }: the new key, visible only now
  let copied = $state(false);
  let tls = $state(null);
  let busy = $state(false);
  let msg = $state({ at: '', text: '', ok: true });

  const day = (s) => new Date(s * 1000).toISOString().slice(0, 10);

  const details = (k) => [t(k.write ? 'key_rw' : 'key_ro'), k.created && t('key_since', { date: day(k.created) }),
    k.last_used ? t('key_used', { date: day(k.last_used) }) : t('key_unused')].filter(Boolean).join(' · ');

  async function load() {
    const k = await api('/api/keys');
    if (k.ok) ({ keys, max, need_password: needPassword } = k.data);
    const h = await api('/api/https');
    if (h.ok) tls = h.data;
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
      msg = { at: '', text: '', ok: true };
    } else {
      msg = { at: 'keys', text: t(r.data.error || 'failed'), ok: false };
    }
    await load();
  }

  async function remove(k) {
    if (!confirm(t('key_delete_confirm', { name: k.name }))) return;
    const r = await api('/api/keys/delete', { id: k.id });
    if (!r.ok) msg = { at: 'keys', text: t(r.data.error || 'failed'), ok: false };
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

  async function https(body) {
    if (body.enabled && !confirm(t('https_confirm'))) return;
    busy = true;
    const r = await api('/api/https', body);
    busy = false;
    msg = r.ok ? { at: 'https', text: t('saved_restart'), ok: true } : { at: 'https', text: t(r.data.error || 'failed'), ok: false };
  }

  onMount(load);
</script>

<section>
  <h2>{t('set_access')}</h2>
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
      {#if msg.at === 'keys'}<div class="msg err wide" role="alert">{msg.text}</div>{/if}
    </div>
  </div>

  <div class="group">
    <div class="group-head">
      <h3>HTTPS</h3>
      <p class="hint">{t('https_desc')}</p>
    </div>
    <div class="fields">
      {#if tls}
        <div class="wide">{t(tls.active ? 'https_on' : tls.enabled ? 'https_failed' : 'https_off')}</div>
        {#if tls.fingerprint}
          <div class="wide"><span class="hint">{t('https_fp', { date: day(tls.until) })}</span><br><code class="fp">{tls.fingerprint}</code></div>
        {/if}
        <div class="wide actions-row">
          {#if tls.enabled}
            <button type="button" class="sec" disabled={busy} onclick={() => https({ enabled: false })}>{t('https_disable')}</button>
            <button type="button" class="sec" disabled={busy} onclick={() => https({ renew: true })}>{t('https_renew')}</button>
          {:else}
            <button type="button" disabled={busy || !session.password_set} onclick={() => https({ enabled: true })}>{t('https_enable')}</button>
          {/if}
        </div>
      {/if}
      {#if msg.at === 'https'}<div class={['msg', 'wide', msg.ok ? 'ok' : 'err']}>{msg.text}</div>{/if}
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
  .fp { font-size: 12px; overflow-wrap: anywhere; }
</style>
