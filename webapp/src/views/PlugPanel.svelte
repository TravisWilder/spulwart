<script>
  // One smart plug per printer: address of a Shelly Plug, optionally with a password. The password
  // is write-only, the device never returns it.
  import { onMount } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t, fmt } from '../lib/i18n.svelte.js';

  let plugs = $state(null);
  let forms = $state({});      // per printer number { host, pass }
  let msg = $state({ id: -1, text: '', ok: true });
  let busy = $state(false);

  async function load() {
    const r = await api('/api/plug', undefined, { timeout: 4000 });
    if (!r.ok) return;
    plugs = r.data.plugs;
    for (const p of plugs) forms[p.printer] ??= { host: p.host, pass: '' };
  }

  async function save(e, p) {
    e.preventDefault();
    const f = forms[p.printer];
    const body = { printer: p.printer, host: f.host.trim() };
    if (f.pass) body.pass = f.pass;
    busy = true;
    const r = await api('/api/plug', body);
    busy = false;
    msg = { id: p.printer, text: r.ok ? t('saved') : t(r.data.error || 'failed'), ok: r.ok };
    if (!r.ok) return;
    f.pass = '';
    await load();
    f.host = plugs.find((x) => x.printer === p.printer)?.host ?? f.host;   // without "http://"
    setTimeout(load, 1500);   // the device is querying the smart plug right now
  }

  async function dropPass(p) {
    const r = await api('/api/plug', { printer: p.printer, host: p.host, pass: '' });
    msg = { id: p.printer, text: r.ok ? t('plug_pass_dropped') : t(r.data.error || 'failed'), ok: r.ok };
    await load();
  }

  const summary = (p) => (p.known ? t('plug_found', { g: p.gen === 1 ? '1' : '2+', s: t(p.on ? 'plug_on' : 'plug_off') })
    + (p.on && p.watts !== undefined ? `, ${fmt(p.watts, p.watts < 10 ? 1 : 0)} W` : '') : p.error ? t(p.error) : t('plug_asking'));

  onMount(() => poll(load, 5000));
</script>

{#if plugs?.length}
  <section>
    <h2>{t('set_plug')}</h2>
    {#each plugs as p (p.printer)}
      <form onsubmit={(e) => save(e, p)}>
        <div class="group">
          <div class="group-head">
            {#if plugs.length > 1}<h3 data-private>{p.name || `${t('printer')} ${p.printer + 1}`}</h3>{/if}
            <p class="hint">{t('plug_desc')}</p>
            {#if p.host}<p class={['state', p.known ? 'ok' : p.error ? 'err' : 'dim']}>{summary(p)}</p>{/if}
          </div>
          <div class="fields">
            <div><label for="plug_host{p.printer}">{t('plug_host')}</label><input id="plug_host{p.printer}" maxlength="80" autocomplete="off" placeholder={t('plug_host_ph')} bind:value={forms[p.printer].host}></div>
            <div>
              <label for="plug_pass{p.printer}">{t('plug_pass')}</label>
              <input id="plug_pass{p.printer}" type="password" maxlength="63" autocomplete="new-password" placeholder={p.pass_set ? `•••••••• ${t('secret_kept')}` : t('plug_pass_ph')} bind:value={forms[p.printer].pass}>
              {#if p.pass_set}<button type="button" class="small sec" onclick={() => dropPass(p)}>{t('plug_pass_drop')}</button>{/if}
            </div>
            <p class="hint wide">{t('plug_hint')}</p>
          </div>
        </div>
        <div class="savebar">
          <button type="submit" disabled={busy}>{t('plug_save')}</button>
          {#if msg.id === p.printer && msg.text}<span class={['msg', msg.ok ? 'ok' : 'err']} role="status">{msg.text}</span>{/if}
        </div>
      </form>
    {/each}
  </section>
{/if}

<style>
  .state { margin: 8px 0 2px; font-size: 13px; }
  .state.ok { color: var(--ok); } .state.err { color: var(--bad); } .state.dim { color: var(--dim); }
  .fields button { margin-top: 6px; }
</style>
