<script>
  import { api, refreshSession } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  let password = $state('');
  let error = $state('');

  async function submit(e) {
    e.preventDefault();
    const r = await api('/api/login', { password });
    password = '';
    if (r.ok) {
      error = '';
      await refreshSession();
    } else {
      error = t(r.data.error || 'failed');
    }
  }
</script>

<section class="login">
  <h2>{t('login')}</h2>
  <form onsubmit={submit}>
    <label for="login_pw">{t('password')}</label>
    <!-- svelte-ignore a11y_autofocus -->
    <input id="login_pw" type="password" autocomplete="current-password" bind:value={password} autofocus>
    <div class="row"><button type="submit" class="wide">{t('login')}</button></div>
  </form>
  {#if error}<div class="msg err">{error}</div>{/if}
</section>

<style>
  .login { width: min(380px, 100%); justify-self: center; margin-top: 8vh; padding: 24px; }
  .wide { width: 100%; }
</style>
