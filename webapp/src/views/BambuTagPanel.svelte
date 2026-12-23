<script>
  // Base key for the RFID tags of Bambu spools: write-only, never returned.
  import { onMount } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  let stored = $state(null);   // null = not read yet
  let key = $state('');
  let busy = $state(false);
  let msg = $state({ ok: true, text: '' });

  async function load() {
    const c = await api('/api/config');
    if (c.ok) stored = !!c.data.bambu_key_set;
  }
  async function send(body, done) {
    busy = true;
    const r = await api('/api/nfc/bambu-key', body);
    busy = false;
    msg = r.ok ? { ok: true, text: done } : { ok: false, text: t(r.data.error || 'failed') };
    if (r.ok) key = '';
    await load();
  }
  function save(e) {
    e.preventDefault();
    send({ key: key.trim() }, t('bk_saved'));
  }
  function clear() {
    if (confirm(t('bk_clear_confirm'))) send({ clear: true }, t('saved'));
  }
  onMount(load);
</script>

<section>
  <h2>{t('bk_title')}</h2>
  <form class="group" onsubmit={save}>
    <div class="group-head">
      <p class="hint">{t('bk_desc')}</p>
    </div>
    <div class="fields">
      {#if stored === false}<div class="wide callout warn"><b>{t('risk_title')}:</b> {t('bk_risk')}</div>{/if}
      <div class="wide">
        <label for="bambu_key">{t('bk_key')}</label>
        <input id="bambu_key" type="password" maxlength="120" autocomplete="off" placeholder={stored ? `•••••••• ${t('secret_kept')}` : t('secret_unset')} bind:value={key}>
      </div>
      <p class="hint wide">{t('bk_hint')}</p>
      <div class="wide row" style="margin:0">
        <button type="submit" disabled={busy || !key.trim()}>{t('save')}</button>
        {#if stored}<button type="button" class="sec" disabled={busy} onclick={clear}>{t('bk_clear')}</button>{/if}
        {#if msg.text}<span class={['msg', msg.ok ? 'ok' : 'err']}>{msg.text}</span>{/if}
      </div>
    </div>
  </form>
</section>
