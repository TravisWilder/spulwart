<script>
  import { onMount } from 'svelte';
  import { api, upload } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { live } from '../lib/live.svelte.js';
  import { running } from '../lib/live.js';
  import UpdateSource from './UpdateSource.svelte';

  let files = $state();
  let progress = $state(-1);
  let msg = $state({ text: '', ok: true });
  let ownLayout = $state(true);
  let version = $state('');

  onMount(async () => {
    const r = await api('/api/status');
    if (r.ok) {
      ownLayout = r.data.device.own_layout;
      version = r.data.device.version;
    }
  });

  async function send() {
    const f = files?.[0];
    if (!f) return;
    progress = 0;
    msg = { text: '', ok: true };
    const r = await upload('/api/ota', f, (p) => (progress = p));
    msg = r.ok ? { text: t('update_done'), ok: true } : { text: `${t('failed')} ${t(r.data.error || String(r.status))}`, ok: false };
  }

  async function reboot() {
    if (!confirm(t('confirm_reboot'))) return;
    const r = await api('/api/reboot', {});
    if (!r.ok) msg = { text: t(r.data.error || 'failed'), ok: false };
  }
</script>

<section>
  <h2>{t('update')}</h2>
  {#if !ownLayout}<div class="callout warn layout">{t('foreign_layout')}</div>{/if}
  <div class="group first">
    <div class="group-head">
      <h3>{t('fw_upload')}</h3>
      <p class="hint">{t('update_hint')}</p>
    </div>
    <div class="fields">
      {#if version}<div class="wide hint">{t('version')}: <b class="ver">{version}</b></div>{/if}
      <div class="wide"><input type="file" accept=".bin" aria-label={t('fw_upload')} bind:files></div>
      {#if progress >= 0}
        <div class="wide prog"><progress value={progress} max="100"></progress><span>{Math.round(progress)} %</span></div>
      {/if}
      <div class="wide actions-row"><button onclick={send} disabled={!files?.length || running(live.st) || (progress >= 0 && progress < 100 && !msg.text)}>{t('upload')}</button></div>
    </div>
  </div>
  {#if ownLayout}<UpdateSource />{/if}
  <div class="group">
    <div class="group-head">
      <h3>{t('restart')}</h3>
      <p class="hint">{t('restart_hint')}</p>
    </div>
    <div class="fields">
      <div class="wide actions-row"><button class="sec" onclick={reboot}>{t('restart')}</button></div>
    </div>
  </div>
  {#if msg.text}<div class={['msg', msg.ok ? 'ok' : 'err']}>{msg.text}</div>{/if}
  <div class="group">
    <div class="group-head">
      <h3>{t('lic_title')}</h3>
      <p class="hint">{t('lic_text')}</p>
    </div>
    <div class="fields">
      <div class="wide"><a href="/licenses" target="_blank" rel="noopener">{t('lic_link')}</a></div>
    </div>
  </div>
</section>

<style>
  .layout { margin-bottom: 8px; }
  .ver { color: var(--fg); font-weight: 600; }
  .prog { display: flex; align-items: center; gap: 10px; font-variant-numeric: tabular-nums; font-size: 13px; }
  .prog progress { flex: 1; accent-color: var(--acc); }
</style>
