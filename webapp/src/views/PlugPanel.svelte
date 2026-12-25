<script>
  // Smart plugs (Shelly) of one printer: its own and those of the AMS with a power adapter of their own. Every AMS HT
  // has one, an AMS 2 Pro may have one. Several AMS can hang on the same plug ("same" names the AMS that has it).
  // The password is write-only, the device never returns it.
  import { onMount } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t, fmt } from '../lib/i18n.svelte.js';

  let { printer } = $props();

  let plug = $state(null);     // of the printer, the AMS in units
  let forms = $state({});      // per plug { host, pass, own: has an adapter, same: AMS whose plug it shares, '' = none }
  const seen = {};             // per plug: what the form was filled with
  let msg = $state({ key: '', text: '', ok: true });
  let busy = $state(false);

  const key = (p) => (p.unit === undefined ? 'printer' : `ht${p.unit}`);
  // ht: an AMS; optional: it may do without an adapter
  const all = $derived((plug ? [plug, ...(plug.units ?? [])] : []).map((p) => ({
    ...p, id: key(p), ht: p.unit !== undefined, optional: p.unit < 128, set: !!p.host || p.same !== undefined })));
  // The plugs this AMS could hang on, too
  const others = (p) => (p.ht ? all.filter((x) => x.ht && x.host && x.unit !== p.unit) : []);
  const formOf = (p) => ({ host: p.host, pass: '', own: !!p.host || p.same !== undefined, same: p.same === undefined ? '' : String(p.same) });

  async function load() {
    const r = await api('/api/plug', undefined, { timeout: 4000 });
    if (!r.ok) return;
    const mine = r.data.plugs.find((p) => p.printer === printer);
    // Only what changed on the device: what is being typed in the other forms stays.
    for (const p of mine ? [mine, ...(mine.units ?? [])] : []) {
      const now = formOf(p), text = JSON.stringify(now), k = key(p);
      if (seen[k] !== text) forms[k] = now;
      seen[k] = text;
    }
    plug = mine ?? null;
  }

  async function send(p, body, done) {
    busy = true;
    const r = await api('/api/plug', { printer, ...(p.ht ? { unit: p.unit } : {}), ...body });
    busy = false;
    msg = { key: p.id, text: r.ok ? done : t(r.data.error || 'failed'), ok: r.ok };
    if (!r.ok) return;
    delete seen[p.id];   // the form shows what the device made of it, e.g. the address without "http://"
    await load();
  }

  async function save(e, p) {
    e.preventDefault();
    const f = forms[p.id];
    const off = p.optional && !f.own;
    const body = !off && f.same !== '' ? { same: Number(f.same) } : { host: off ? '' : f.host.trim() };
    if (f.pass && body.host) body.pass = f.pass;
    await send(p, body, t('saved'));
    setTimeout(load, 1500);   // the device is querying the smart plug right now
  }

  const summary = (p) => (p.known ? t('plug_found', { g: p.gen === 1 ? '1' : '2+', s: t(p.on ? 'plug_on' : 'plug_off') })
    + (p.on && p.watts !== undefined ? `, ${fmt(p.watts, p.watts < 10 ? 1 : 0)} W` : '') : p.error ? t(p.error) : t('plug_asking'));

  onMount(() => poll(load, 5000));
</script>

{#each all as p (p.id)}
  <form class="group" onsubmit={(e) => save(e, p)}>
    <div class="group-head">
      <h3>{p.optional ? t('set_adapter', { u: p.name }) : p.ht ? t('set_plug_ht', { u: p.name }) : t('set_plug')}</h3>
      {#if !p.optional}<p class="hint">{t(p.ht ? 'plug_ht_desc' : 'plug_desc')}</p>{/if}
    </div>
    <div class="fields">
      {#if p.optional}
        <label class="wide check"><input type="checkbox" bind:checked={forms[p.id].own}> {t('adapter_own')}</label>
      {/if}
      {#if !p.optional || forms[p.id].own}
      {#if p.optional}<p class="hint wide">{t('adapter_hint')}</p>{/if}
      {#if others(p).length}
        <div class="wide"><label for="plug_same_{p.id}">{t('plug_which')}</label>
          <select id="plug_same_{p.id}" bind:value={forms[p.id].same}>
            <option value="">{t('plug_which_own')}</option>
            {#each others(p) as x (x.unit)}<option value={String(x.unit)}>{t('plug_which_same', { u: x.name })}</option>{/each}
          </select></div>
      {/if}
      {#if forms[p.id].same === ''}
      <div><label for="plug_host_{p.id}">{t('plug_host')}</label><input id="plug_host_{p.id}" maxlength="80" autocomplete="off" placeholder={t('plug_host_ph')} bind:value={forms[p.id].host}></div>
      <div><label for="plug_pass_{p.id}">{t('plug_pass')}</label><input id="plug_pass_{p.id}" type="password" maxlength="63" autocomplete="new-password" placeholder={p.pass_set ? `•••••••• ${t('secret_kept')}` : t('plug_pass_ph')} bind:value={forms[p.id].pass}></div>
      {#if p.host}<p class={['wide', 'state', p.known ? 'ok' : p.error ? 'err' : 'dim']}>{summary(p)}</p>{/if}
      {/if}
      <p class="hint wide">{t(p.ht ? 'plug_ht_hint' : 'plug_hint')}</p>
      {/if}
      {#if !p.optional || forms[p.id].own || p.set}
      <div class="wide actions-row">
        <button type="submit" disabled={busy || (p.optional && forms[p.id].own && forms[p.id].same === '' && !forms[p.id].host.trim())}>{t('plug_save')}</button>
        {#if p.pass_set}<button type="button" class="sec" disabled={busy} onclick={() => send(p, { host: p.host, pass: '' }, t('plug_pass_dropped'))}>{t('plug_pass_drop')}</button>{/if}
        {#if msg.key === p.id && msg.text}<span class={['msg', msg.ok ? 'ok' : 'err']} role="status">{msg.text}</span>{/if}
      </div>
      {/if}
    </div>
  </form>
{/each}

<style>
  .state { font-size: 13px; }
  .state.ok { color: var(--ok); } .state.err { color: var(--bad); } .state.dim { color: var(--dim); }
  .actions-row .msg { margin: 0; }
</style>
