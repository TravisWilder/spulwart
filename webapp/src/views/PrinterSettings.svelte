<script>
  // Printer settings in tabs: what applies to all printers, then one tab per printer (connection, display,
  // sockets, automatic drying) and an empty form to add one. The tab comes from the address. The access
  // code is write-only, the device never returns it.
  import { onMount, untrack } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { withPrinter } from '../lib/printers.js';
  import { select } from '../lib/printers.svelte.js';
  import { printerTab, settingsHash } from '../lib/route.js';
  import { showCurrent } from '../lib/tabs.js';
  import AutoDryPanel from './AutoDryPanel.svelte';
  import BambuTagPanel from './BambuTagPanel.svelte';
  import PlugPanel from './PlugPanel.svelte';
  import ProfilesPanel from './ProfilesPanel.svelte';
  import SlicerPanel from './SlicerPanel.svelte';

  let { part = '' } = $props();

  let data = $state(null);
  let forms = $state({});      // input per printer, 'new' = one to add; kept when another tab is open
  let busy = $state(false);
  let msg = $state({ text: '', ok: true });

  const list = $derived(data?.printers ?? []);
  const tab = $derived(printerTab(part, list));
  const p = $derived(list.find((x) => x.id === tab) ?? null);
  const f = $derived(forms[p ? p.id : 'new']);
  const nameOf = (x) => x.name || `${t('printer')} ${x.id + 1}`;
  const shortPin = (s) => (s.length > 20 ? `${s.slice(0, 8)}…${s.slice(-8)}` : s);
  const blank = () => ({ name: '', host: '', serial: '', code: '' });
  const none = () => ({ text: '', ok: true });
  const unsaved = (x) => ['name', 'host', 'serial'].some((k) => forms[x.id][k] !== x[k]) || !!forms[x.id].code;
  const open = (part) => { location.hash = settingsHash('printer', part); };

  // saved: printer whose input is replaced by what the device has stored.
  async function load(saved) {
    const r = await api('/api/printers');
    if (!r.ok) { msg = { text: t(r.data.error || 'failed'), ok: false }; return; }
    for (const x of r.data.printers) if (x.id === saved || !forms[x.id]) forms[x.id] = { name: x.name, host: x.host, serial: x.serial, code: '' };
    forms.new ??= blank();
    data = r.data;
  }

  async function save(e) {
    e.preventDefault();
    const body = { name: f.name.trim(), host: f.host.trim(), serial: f.serial.trim() };
    const adding = !p;
    if (p) body.id = p.id;
    if (f.code) body.code = f.code;
    // A different serial number is a different printer: the device forgets what belonged to the old one.
    if (p && p.serial && body.serial !== p.serial && !confirm(t('printer_serial_ask', { n: nameOf(p) }))) return;
    busy = true;
    const r = await api('/api/printers/save', body);
    busy = false;
    if (!r.ok) { msg = { text: t(r.data.error || 'failed'), ok: false }; return; }
    await load(adding ? r.data.id : body.id);
    if (adding) { open(r.data.id); forms.new = blank(); }
    msg = { text: t('saved'), ok: true };
  }

  async function options(body) {
    const r = await api('/api/printers/options', { id: p.id, ...body });
    msg = { text: r.ok ? t('saved') : t(r.data.error || 'failed'), ok: r.ok };
    await load();
  }

  async function remove() {
    if (!confirm(t('printer_remove_ask', { n: nameOf(p) }))) return;
    const id = p.id;
    const r = await api('/api/printers/delete', { id });
    if (r.ok) open(list.find((x) => x.id !== id)?.id ?? 'new');
    await load();
    if (r.ok) delete forms[id];
    msg = r.ok ? { text: t('printer_removed'), ok: true } : { text: t(r.data.error || 'failed'), ok: false };
  }

  async function trustReset() {
    if (!confirm(t('confirm_trust'))) return;
    await api(withPrinter('/api/printer/trust-reset', p.id), {});
    await load();
  }

  // The rest of the app shows the printer that was looked at last.
  $effect(() => { if (p) { const id = p.id; untrack(() => select(id)); } });

  let bar = $state();
  $effect(() => { void tab; showCurrent(bar); });
  onMount(() => { load(); });
</script>

{#if data}
  {#snippet link(id, x, title)}
    <a href={settingsHash('printer', id)} class={{ active: tab === id }} aria-current={tab === id ? 'page' : undefined} {title} onclick={() => { msg = none(); }}
      data-private={x ? '' : undefined}>
      {#if x}{nameOf(x)}{#if unsaved(x)}<span class="dot" title={t('unsaved')}></span>{/if}{:else if id === 'new'}+ {t('printer_add')}{:else}{t('all_printers')}{/if}
    </a>
  {/snippet}
  <nav class="tabs" bind:this={bar} aria-label={t('printer_pick')}>
    {@render link('all')}
    {#each list as x (x.id)}{@render link(x.id, x)}{/each}
    {#if list.length < data.max || tab === 'new'}{@render link('new', null, t('printer_add_hint', { n: data.max }))}{/if}
  </nav>

  {#if tab === 'all'}
    <SlicerPanel />
    <ProfilesPanel />
    <BambuTagPanel />
  {:else}
  <section class="one">
    <h2 data-private={p ? '' : undefined}>{p ? nameOf(p) : t('printer_add')}</h2>
    <form class="group" onsubmit={save}>
      <div class="group-head">
        <h3>{t('printer_conn')}</h3>
        <p class="hint">{t('printer_desc')}</p>
      </div>
      <div class="fields">
        <div><label for="p_name">{t('printer_name')}</label><input id="p_name" maxlength="31" autocomplete="off" bind:value={f.name}></div>
        <div><label for="p_host">{t('printer_host')}</label><input id="p_host" required maxlength="63" autocomplete="off" bind:value={f.host}></div>
        <div><label for="p_serial">{t('printer_serial')}</label><input id="p_serial" required maxlength="31" autocomplete="off" bind:value={f.serial}></div>
        <div><label for="p_code">{t('printer_code')}</label><input id="p_code" type="password" required={!p?.code_set} maxlength="31" autocomplete="new-password" placeholder={p?.code_set ? `•••••••• ${t('secret_kept')}` : ''} bind:value={f.code}></div>
        {#if p}
          <div class="pin wide">
            <span class="k">{t('pin')}</span>
            {#if p.pin}<code title={p.pin}>{shortPin(p.pin)}</code> <button type="button" class="small sec" onclick={trustReset}>{t('trust_reset')}</button>
            {:else}<span class="hint">{t('none')}</span>{/if}
          </div>
        {/if}
        <div class="wide actions-row">
          <button type="submit" disabled={busy}>{t('printer_save')}</button>
          {#if !p && list.length}<button type="button" class="sec" onclick={() => { msg = none(); forms.new = blank(); open('all'); }}>{t('cancel')}</button>{/if}
          {#if p && p.id > 0}<button type="button" class="sec" onclick={remove}>{t('printer_remove')}</button>{/if}
          {#if msg.text}<span class={['msg', msg.ok ? 'ok' : 'err']} role="status">{msg.text}</span>{/if}
        </div>
      </div>
    </form>
    {#if p}
      {#key p.id}
        <div class="group">
          <div class="group-head">
            <h3>{t('printer_view')}</h3>
            <p class="hint">{t('hide_external_hint')}</p>
          </div>
          <div class="fields">
            <label class="wide check"><input type="checkbox" checked={p.hide_external} onchange={(e) => options({ hide_external: e.target.checked })}> {t('hide_external')}</label>
          </div>
        </div>
        <PlugPanel printer={p.id} />
        <AutoDryPanel printer={p.id} />
      {/key}
    {/if}
  </section>
  {/if}
{:else if msg.text}
  <div class="msg err" role="alert">{msg.text}</div>
{/if}

<style>
  .tabs { display: flex; gap: 4px; overflow-x: auto; scrollbar-width: none; min-width: 0; }
  .tabs a { padding: 7px 14px; border: 1px solid transparent; border-radius: 8px; color: var(--dim); text-decoration: none; white-space: nowrap; font-size: 14px; }
  .tabs a:hover { color: var(--fg); }
  .tabs a:focus-visible { outline-offset: -2px; }
  .tabs a.active { color: var(--fg); border-color: var(--line); background: var(--card); }
  .pin { display: flex; align-items: center; gap: 8px; flex-wrap: wrap; font-size: 13px; }
  .pin .k { color: var(--dim); }
  .pin code { background: var(--bg); border: 1px solid var(--line); border-radius: 4px; padding: 3px 7px; }
  .actions-row .msg { margin: 0; }
</style>
