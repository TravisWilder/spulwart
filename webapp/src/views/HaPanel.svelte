<script>
  // Home Assistant: the user's broker. Spulwart reports values through MQTT Discovery,
  // Home Assistant creates the device by itself. The password is never returned.
  import { onMount } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  let f = $state({ host: '', port: '1883', user: '', pass: '', prefix: 'homeassistant' });
  let passSet = $state(false);
  let passClear = $state(false);
  let st = $state(null);
  let msg = $state({ text: '', ok: true });
  let busy = $state(false);
  let loaded = false;

  async function load(withFields) {
    const r = await api('/api/ha', undefined, { timeout: 4000 });
    if (!r.ok) return;
    st = r.data.status;
    passSet = !!r.data.pass_set;
    if (withFields || !loaded) {
      f = { host: r.data.host || '', port: String(r.data.port || 1883), user: r.data.user || '', pass: '', prefix: r.data.prefix || 'homeassistant' };
      passClear = false;
      loaded = true;
    }
  }

  async function save(e) {
    e.preventDefault();
    const body = { host: f.host.trim(), port: Number(f.port) || 1883, user: f.user.trim(), prefix: f.prefix.trim() };
    if (f.pass) body.pass = f.pass;
    if (passClear) body.pass_clear = true;
    busy = true;
    const r = await api('/api/ha', body);
    busy = false;
    f.pass = '';
    msg = r.ok ? { text: t('saved'), ok: true } : { text: t(r.data.error || 'failed'), ok: false };
    await load(true);
  }

  async function remove() {
    if (!confirm(t('ha_remove_confirm'))) return;
    busy = true;
    await api('/api/ha/remove', {});
    busy = false;
    msg = { text: t('ha_removed'), ok: true };
    setTimeout(() => load(true), 1500);
  }

  const keepHint = (isSet) => (isSet ? `•••••••• ${t('secret_kept')}` : t('ha_pass_none'));
  const linkText = (s) => (s ? t('ha_link_' + s.link) : '');
  const linkClass = (s) => (s?.link === 'connected' ? 'ok' : s?.link === 'error' ? 'err' : 'dim');

  onMount(() => poll(() => load(false), 5000));
</script>

<section>
  <h2>{t('ha_title')}</h2>
  <form onsubmit={save}>
    <div class="group">
      <div class="group-head">
        <h3>{t('ha_broker')}</h3>
        <p class="hint">{t('ha_desc')}</p>
        {#if st}
          <p class={['state', linkClass(st)]}>
            {linkText(st)}{#if st.error && st.link === 'error'} · {t('ha_err_' + st.error)}{/if}
          </p>
          {#if st.link === 'connected'}<p class="hint">{t('ha_published', { n: st.published })}</p>{/if}
        {/if}
      </div>
      <div class="fields">
        <div><label for="ha_host">{t('ha_host')}</label><input id="ha_host" maxlength="63" autocomplete="off" placeholder={t('ha_host_ph')} bind:value={f.host}></div>
        <div><label for="ha_port">{t('ha_port')}</label><input id="ha_port" type="number" min="1" max="65535" bind:value={f.port}></div>
        <div><label for="ha_user">{t('ha_user')}</label><input id="ha_user" maxlength="63" autocomplete="off" bind:value={f.user}></div>
        <div><label for="ha_pass">{t('ha_pass')}</label><input id="ha_pass" type="password" maxlength="63" autocomplete="new-password" placeholder={keepHint(passSet)} bind:value={f.pass}></div>
        {#if passSet}<label class="check wide"><input type="checkbox" bind:checked={passClear}> {t('ha_pass_clear')}</label>{/if}
        <div><label for="ha_prefix">{t('ha_prefix')}</label><input id="ha_prefix" maxlength="31" autocomplete="off" bind:value={f.prefix}></div>
        {#if st?.base}<div class="hint topic"><span>{t('ha_topics')}</span> <code data-private>{st.base}/…</code></div>{/if}
        <p class="hint wide">{t('ha_hint')}</p>
      </div>
    </div>
    <div class="savebar">
      <button type="submit" disabled={busy}>{t('save')}</button>
      {#if st && st.link === 'connected'}<button type="button" class="sec" disabled={busy} onclick={remove}>{t('ha_remove')}</button>{/if}
      {#if msg.text}<span class={['msg', msg.ok ? 'ok' : 'err']}>{msg.text}</span>{/if}
    </div>
  </form>
</section>

<style>
  .state { margin: 8px 0 2px; font-size: 13px; }
  .state.ok { color: var(--ok); } .state.err { color: var(--bad); } .state.dim { color: var(--dim); }
  .topic { align-self: end; }
  .topic code { background: var(--bg); border: 1px solid var(--line); border-radius: 4px; padding: 2px 6px; }
</style>
