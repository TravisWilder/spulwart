<script>
  // Sign-in with the password. Before there is one (Wi-Fi came over USB), with the code on the display;
  // the link of the install page and the QR code on the display carry it (#setup=…).
  import { onMount } from 'svelte';
  import { api, refreshSession, session } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  let password = $state('');
  let error = $state('');

  const first = $derived(!session.password_set);

  onMount(() => {
    const m = location.hash.match(/^#setup=(\w+)$/);
    if (!m) return;
    history.replaceState(null, '', location.pathname);
    if (first) { password = m[1]; submit(); }
  });

  async function submit(e) {
    e?.preventDefault();
    const r = await api('/api/login', { password });
    password = '';
    if (r.ok) {
      error = '';
      await refreshSession();
    } else {
      error = t(first && r.data.error === 'wrong_password' ? 'setup_code_wrong' : r.data.error || 'failed');
    }
  }
</script>

<section class="login">
  <h2>{t(first ? 'first_setup' : 'login')}</h2>
  {#if first}<p class="hint">{t('setup_code_hint')}</p>{/if}
  <form onsubmit={submit}>
    <label for="login_pw">{t(first ? 'setup_code' : 'password')}</label>
    <!-- svelte-ignore a11y_autofocus -->
    <input id="login_pw" type={first ? 'text' : 'password'} autocomplete={first ? 'off' : 'current-password'} autocapitalize="none" bind:value={password} autofocus>
    <div class="row"><button type="submit" class="wide">{t(first ? 'continue' : 'login')}</button></div>
  </form>
  {#if error}<div class="msg err">{error}</div>{/if}
</section>

<style>
  .login { width: min(380px, 100%); justify-self: center; margin-top: 8vh; padding: 24px; }
  .wide { width: 100%; }
</style>
