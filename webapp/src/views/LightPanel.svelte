<script>
  // Shelf light: address of a WLED device, brightness and duration. Which LEDs belong to a
  // location is set in the location's dialog (Storage tab).
  import { onMount } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  let f = $state({ host: '', brightness: 60, seconds: 20 });
  let st = $state(null);
  let msg = $state({ text: '', ok: true });
  let busy = $state(false);
  let loaded = false;

  async function load() {
    const r = await api('/api/light', undefined, { timeout: 4000 });
    if (!r.ok) return;
    st = r.data;
    if (!loaded) f = { host: st.host, brightness: st.brightness, seconds: st.seconds };
    loaded = true;
  }

  async function save(e) {
    e.preventDefault();
    busy = true;
    const r = await api('/api/light', { host: f.host.trim(), brightness: Number(f.brightness), seconds: Number(f.seconds) });
    busy = false;
    msg = r.ok ? { text: t('saved'), ok: true } : { text: t(r.data.error || 'failed'), ok: false };
    if (r.ok) setTimeout(load, 1500);   // the device is querying WLED right now
  }

  onMount(() => poll(load, 5000));
</script>

<section>
  <h2>{t('part_light')}</h2>
  <form onsubmit={save}>
    <div class="group">
      <div class="group-head">
        <h3>{t('light_wled')}</h3>
        <p class="hint">{t('light_desc')}</p>
        {#if st?.host}
          <p class={['state', st.error ? 'err' : st.leds ? 'ok' : 'dim']}>
            {st.error ? t(st.error) : st.leds ? t('light_ok', { n: st.leds }) : t('light_unknown')}
          </p>
        {/if}
      </div>
      <div class="fields">
        <div class="wide"><label for="light_host">{t('light_host')}</label><input id="light_host" maxlength="63" autocomplete="off" placeholder={t('light_host_ph')} bind:value={f.host}></div>
        <div><label for="light_bri">{t('brightness')}: {f.brightness} %</label><input id="light_bri" type="range" min="5" max="100" step="5" bind:value={f.brightness}></div>
        <div><label for="light_s">{t('light_seconds')}</label><input id="light_s" type="number" min="3" max="300" required bind:value={f.seconds}></div>
        <p class="hint wide">{t('light_hint')} <a href="#storage">{t('nav_storage')}</a></p>
      </div>
    </div>
    <div class="savebar">
      <button type="submit" disabled={busy}>{t('save')}</button>
      {#if msg.text}<span class={['msg', msg.ok ? 'ok' : 'err']}>{msg.text}</span>{/if}
    </div>
  </form>
</section>

<style>
  .state { margin: 8px 0 2px; font-size: 13px; }
  .state.ok { color: var(--ok); } .state.err { color: var(--bad); } .state.dim { color: var(--dim); }
</style>
