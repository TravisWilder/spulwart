<script>
  // Smart plugs (Shelly) of one printer: its own and one for each AMS HT, which has its own power supply.
  // The password is write-only, the device never returns it.
  import { onMount } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t, fmt } from '../lib/i18n.svelte.js';

  let { printer } = $props();

  let plug = $state(null);     // of the printer, the AMS HT in units
  let forms = $state({});      // per plug { host, pass }
  let msg = $state({ key: '', text: '', ok: true });
  let busy = $state(false);

  const key = (p) => (p.unit === undefined ? 'printer' : `ht${p.unit}`);
  const all = $derived((plug ? [plug, ...(plug.units ?? [])] : []).map((p) => ({ ...p, id: key(p), ht: p.unit !== undefined })));

  async function load() {
    const r = await api('/api/plug', undefined, { timeout: 4000 });
    if (!r.ok) return;
    const mine = r.data.plugs.find((p) => p.printer === printer);
    for (const p of mine ? [mine, ...(mine.units ?? [])] : []) forms[key(p)] ??= { host: p.host, pass: '' };
    plug = mine ?? null;
  }

  async function send(p, body, done) {
    busy = true;
    const r = await api('/api/plug', { printer, ...(p.ht ? { unit: p.unit } : {}), ...body });
    busy = false;
    msg = { key: p.id, text: r.ok ? done : t(r.data.error || 'failed'), ok: r.ok };
    if (r.ok) await load();
    return r.ok;
  }

  async function save(e, p) {
    e.preventDefault();
    const f = forms[p.id];
    const body = { host: f.host.trim() };
    if (f.pass) body.pass = f.pass;
    if (!(await send(p, body, t('saved')))) return;
    f.pass = '';
    f.host = all.find((x) => x.id === p.id)?.host ?? f.host;   // without "http://"
    setTimeout(load, 1500);   // the device is querying the smart plug right now
  }

  const summary = (p) => (p.known ? t('plug_found', { g: p.gen === 1 ? '1' : '2+', s: t(p.on ? 'plug_on' : 'plug_off') })
    + (p.on && p.watts !== undefined ? `, ${fmt(p.watts, p.watts < 10 ? 1 : 0)} W` : '') : p.error ? t(p.error) : t('plug_asking'));

  onMount(() => poll(load, 5000));
</script>

{#each all as p (p.id)}
  <form class="group" onsubmit={(e) => save(e, p)}>
    <div class="group-head">
      <h3>{p.ht ? t('set_plug_ht', { u: p.name }) : t('set_plug')}</h3>
      <p class="hint">{t(p.ht ? 'plug_ht_desc' : 'plug_desc')}</p>
    </div>
    <div class="fields">
      <div><label for="plug_host_{p.id}">{t('plug_host')}</label><input id="plug_host_{p.id}" maxlength="80" autocomplete="off" placeholder={t('plug_host_ph')} bind:value={forms[p.id].host}></div>
      <div><label for="plug_pass_{p.id}">{t('plug_pass')}</label><input id="plug_pass_{p.id}" type="password" maxlength="63" autocomplete="new-password" placeholder={p.pass_set ? `•••••••• ${t('secret_kept')}` : t('plug_pass_ph')} bind:value={forms[p.id].pass}></div>
      {#if p.host}<p class={['wide', 'state', p.known ? 'ok' : p.error ? 'err' : 'dim']}>{summary(p)}</p>{/if}
      <p class="hint wide">{t(p.ht ? 'plug_ht_hint' : 'plug_hint')}</p>
      <div class="wide actions-row">
        <button type="submit" disabled={busy}>{t('plug_save')}</button>
        {#if p.pass_set}<button type="button" class="sec" disabled={busy} onclick={() => send(p, { host: p.host, pass: '' }, t('plug_pass_dropped'))}>{t('plug_pass_drop')}</button>{/if}
        {#if msg.key === p.id && msg.text}<span class={['msg', msg.ok ? 'ok' : 'err']} role="status">{msg.text}</span>{/if}
      </div>
    </div>
  </form>
{/each}

<style>
  .state { font-size: 13px; }
  .state.ok { color: var(--ok); } .state.err { color: var(--bad); } .state.dim { color: var(--dim); }
  .actions-row .msg { margin: 0; }
</style>
