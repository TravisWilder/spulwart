<script>
  // HTTPS of the web app (web_access.cpp). Its buttons act at once, the save button around it is not involved.
  import { onMount } from 'svelte';
  import { api, session } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  let tls = $state(null);
  let busy = $state(false);
  let msg = $state({ text: '', ok: true });

  const day = (s) => new Date(s * 1000).toISOString().slice(0, 10);

  async function load() {
    const h = await api('/api/https');
    if (h.ok) tls = h.data;
  }

  async function https(body) {
    if (body.enabled && !confirm(t('https_confirm'))) return;
    busy = true;
    const r = await api('/api/https', body);
    busy = false;
    msg = r.ok ? { text: t('saved_restart'), ok: true } : { text: t(r.data.error || 'failed'), ok: false };
  }

  onMount(load);
</script>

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
    {#if msg.text}<div class={['msg', 'wide', msg.ok ? 'ok' : 'err']}>{msg.text}</div>{/if}
  </div>
</div>

<style>
  .fp { font-size: 12px; overflow-wrap: anywhere; }
</style>
