<script>
  // Only with web access without a password: allow job control (pause, stop) separately.
  // Allowing it requires the password if this browser is not signed in.
  import { api, refreshSession, session } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  let password = $state('');
  let busy = $state(false);
  let error = $state('');

  async function set(allow) {
    busy = true;
    const r = await api('/api/session/control', allow && !session.control ? { allow, password } : { allow });
    busy = false;
    password = '';
    error = r.ok ? '' : t(r.data.error || 'failed');
    if (r.ok) await refreshSession();
  }
  // Sits inside the settings form: Enter must not submit that one.
  function enter(e) {
    if (e.key !== 'Enter') return;
    e.preventDefault();
    if (password) set(true);
  }
</script>

<div class="wide access">
  {#if session.control_open}
    <span>{t('ctl_access_on')}</span>
    <button type="button" class="sec small" disabled={busy} onclick={() => set(false)}>{t('ctl_access_lock')}</button>
  {:else if session.control}
    <span>{t('ctl_access_own')}</span>
    <button type="button" class="sec small" disabled={busy} onclick={() => set(true)}>{t('ctl_access_allow')}</button>
  {:else}
    <label for="ctl_password">{t('ctl_access_off')}</label>
    <div class="row">
      <input id="ctl_password" type="password" maxlength="64" autocomplete="current-password" placeholder={t('ctl_access_pw')} bind:value={password} onkeydown={enter}>
      <button type="button" class="sec" disabled={busy || !password} onclick={() => set(true)}>{t('ctl_access_allow')}</button>
    </div>
  {/if}
  {#if error}<div class="msg err" role="alert">{error}</div>{/if}
</div>

<style>
  .access > span { margin-right: 10px; }
  .row { display: flex; gap: 8px; max-width: 420px; }
  .row input { flex: 1; min-width: 0; }
</style>
