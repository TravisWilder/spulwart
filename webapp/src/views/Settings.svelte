<script>
  // Settings in sub-tabs. Each tab saves only its own fields; input in the
  // others is kept when switching (dot on the tab).
  import { onMount } from 'svelte';
  import { api, session, refreshSession } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { settingsTabs } from '../lib/route.js';
  import { browserZone } from '../lib/timezone.js';
  import TimezoneField from './TimezoneField.svelte';
  import ScalePanel from './ScalePanel.svelte';
  import SpoolTypesPanel from './SpoolTypesPanel.svelte';
  import PlugPanel from './PlugPanel.svelte';
  import PrintersPanel from './PrintersPanel.svelte';
  import SlicerPanel from './SlicerPanel.svelte';
  import ProfilesPanel from './ProfilesPanel.svelte';
  import BambuTagPanel from './BambuTagPanel.svelte';
  import ControlAccess from './ControlAccess.svelte';
  import HaPanel from './HaPanel.svelte';
  import LightPanel from './LightPanel.svelte';
  import AccessPanel from './AccessPanel.svelte';
  import Backup from './Backup.svelte';
  import Update from './Update.svelte';

  let { firstSetup, sub = 'general' } = $props();

  // Fields per form. secret: write-only, the stored value is never returned.
  const forms = {
    general: { plain: ['web_open', 'screen_off', 'brightness', 'rotated', 'timezone', 'timezone_name'], secret: ['web_password'] },
    network: { plain: ['wifi_ssid', 'hostname'], secret: ['wifi_pass'] },
    printer: { plain: ['printer_name', 'printer_host', 'printer_serial'], secret: ['printer_code'] },
  };
  const defaults = {
    web_password: '', web_open: false, screen_off: 300, brightness: 80, rotated: false, timezone: '', timezone_name: '',
    wifi_ssid: '', wifi_pass: '', hostname: '',
    printer_name: '', printer_host: '', printer_serial: '', printer_code: '',
  };
  let f = $state({ ...defaults });
  let orig = $state({ ...defaults });   // last read from the device
  let pin = $state('');
  // Is a secret already stored?
  let stored = $state({ wifi_pass: false, printer_code: false });
  // Seconds; 0 = never. The display offers 1, 5, 15 min and never.
  const screenOffChoices = [30, 60, 120, 300, 600, 900, 1800, 3600, 0];
  let msg = $state({ form: '', text: '', ok: true });
  let busy = $state(false);

  const dirty = (name) => {
    const form = forms[name];
    return !!form && [...form.plain, ...form.secret].some((k) => f[k] !== orig[k]);
  };

  // Reads the values from the device; takes over only the fields of the given forms.
  async function load(names = Object.keys(forms)) {
    const r = await api('/api/config');
    if (!r.ok) return;
    for (const k of names.flatMap((n) => forms[n].plain)) {
      if (r.data[k] === undefined) continue;
      f[k] = orig[k] = r.data[k];
    }
    if (firstSetup) {   // suggestion: time zone of the browser
      const z = browserZone();
      if (z) { f.timezone = z.posix; f.timezone_name = z.name; }
    }
    pin = r.data.printer_pin || '';
    stored = { wifi_pass: !!r.data.wifi_pass_set, printer_code: !!r.data.printer_code_set };
  }

  function offLabel(s) {
    if (s === 0) return t('never');
    return s < 60 ? `${s} s` : `${s / 60} min`;
  }

  // Placeholder of the password fields: shows whether one is already stored.
  const keepHint = (isSet, unset) => (isSet ? `•••••••• ${t('secret_kept')}` : unset);
  // Fingerprint shortened, in full in the tooltip.
  const shortPin = (p) => (p.length > 20 ? `${p.slice(0, 8)}…${p.slice(-8)}` : p);

  async function save(e, form) {
    e.preventDefault();
    const names = firstSetup ? Object.keys(forms) : [form];
    const body = {};
    for (const k of names.flatMap((n) => forms[n].plain)) {
      if (firstSetup && ['web_open', 'screen_off', 'brightness', 'rotated'].includes(k)) continue;   // only configurable once the password is set
      body[k] = typeof f[k] === 'string' ? f[k].trim() : f[k];
    }
    const secrets = names.flatMap((n) => forms[n].secret);
    for (const k of secrets) if (f[k]) body[k] = f[k];
    if (!body.wifi_ssid) delete body.wifi_ssid;
    busy = true;
    const r = await api('/api/config', body);
    busy = false;
    for (const k of secrets) f[k] = '';
    if (!r.ok) {
      msg = { form, text: t(r.data.error || 'failed'), ok: false };
      return;
    }
    msg = { form, text: t(r.data.restart ? 'saved_restart' : 'saved'), ok: true };
    for (const k of Object.keys(body)) if (!secrets.includes(k)) f[k] = orig[k] = body[k];
    if (r.data.logged_out || firstSetup || (form === 'general' && session.open !== f.web_open)) await refreshSession();
    else if (!r.data.restart) load(names);
  }

  async function trustReset() {
    if (!confirm(t('confirm_trust'))) return;
    await api('/api/printer/trust-reset', {});
    load([]);
  }

  onMount(() => { load(); });

  // Narrow screen: the selected tab should be visible in the scrollable bar.
  let bar = $state();
  $effect(() => {
    const a = bar?.querySelector(`[href="#settings/${sub}"]`);
    if (a) bar.scrollLeft = a.offsetLeft - bar.offsetLeft - (bar.clientWidth - a.offsetWidth) / 2;
  });
</script>

{#snippet access()}
  <div class="group">
    <div class="group-head">
      <h3>{t('web_access')}</h3>
      <p class="hint">{t('web_access_desc')}</p>
    </div>
    <div class="fields">
      <div>
        <label for="web_password">{t('new_password')}</label>
        <input id="web_password" type="password" autocomplete="new-password" maxlength="64"
          placeholder={keepHint(session.password_set, t('pw_min'))} bind:value={f.web_password}>
      </div>
      {#if !firstSetup && session.password_set}
        <label class="check wide"><input type="checkbox" bind:checked={f.web_open}> {t('web_open')}</label>
        {#if f.web_open}<div class="callout warn wide">{t('web_open_warn')}</div>{/if}
        {#if f.web_open && session.open}<ControlAccess />{/if}
      {/if}
    </div>
  </div>
{/snippet}

{#snippet display()}
  <div class="group">
    <div class="group-head">
      <h3>{t('display')}</h3>
      <p class="hint">{t('display_desc')}</p>
    </div>
    <div class="fields">
      <div>
        <label for="screen_off">{t('screen_off')}</label>
        <select id="screen_off" bind:value={f.screen_off}>
          {#if !screenOffChoices.includes(f.screen_off)}<option value={f.screen_off}>{offLabel(f.screen_off)}</option>{/if}
          {#each screenOffChoices as c (c)}<option value={c}>{offLabel(c)}</option>{/each}
        </select>
      </div>
      <div>
        <label for="brightness">{t('brightness')}: {f.brightness} %</label>
        <input id="brightness" type="range" min="10" max="100" step="5" bind:value={f.brightness}>
      </div>
      <p class="hint wide">{t('screen_off_hint')}</p>
      <label class="check wide"><input type="checkbox" bind:checked={f.rotated}> {t('rotated')}</label>
    </div>
  </div>
{/snippet}

{#snippet clock()}
  <div class="group">
    <div class="group-head">
      <h3>{t('timezone')}</h3>
      <p class="hint">{t('timezone_desc')}</p>
    </div>
    <div class="fields">
      <TimezoneField bind:posix={f.timezone} bind:name={f.timezone_name} />
    </div>
  </div>
{/snippet}

{#snippet wifi()}
  <div class="group">
    <div class="group-head">
      <h3>{t('wifi')}</h3>
      <p class="hint">{t('wifi_desc')}</p>
    </div>
    <div class="fields">
      <div><label for="wifi_ssid">{t('ssid')}</label><input id="wifi_ssid" maxlength="32" autocomplete="off" bind:value={f.wifi_ssid}></div>
      <div><label for="wifi_pass">{t('wifi_pass')}</label><input id="wifi_pass" type="password" maxlength="63" autocomplete="new-password" placeholder={keepHint(stored.wifi_pass, t('secret_unset'))} bind:value={f.wifi_pass}></div>
    </div>
  </div>
  <div class="group">
    <div class="group-head">
      <h3>{t('device')}</h3>
      <p class="hint">{t('device_desc')}</p>
    </div>
    <div class="fields">
      <div><label for="hostname">{t('hostname')}</label><input id="hostname" maxlength="32" autocomplete="off" bind:value={f.hostname}></div>
    </div>
  </div>
{/snippet}

{#snippet printer()}
  <div class="group">
    <div class="group-head">
      <h3>{t(firstSetup ? 'printer' : 'printer_conn')}</h3>
      <p class="hint">{t('printer_desc')}</p>
    </div>
    <div class="fields">
      <div><label for="printer_name">{t('printer_name')}</label><input id="printer_name" maxlength="31" autocomplete="off" bind:value={f.printer_name}></div>
      <div><label for="printer_host">{t('printer_host')}</label><input id="printer_host" maxlength="63" autocomplete="off" bind:value={f.printer_host}></div>
      <div><label for="printer_serial">{t('printer_serial')}</label><input id="printer_serial" maxlength="31" autocomplete="off" bind:value={f.printer_serial}></div>
      <div><label for="printer_code">{t('printer_code')}</label><input id="printer_code" type="password" maxlength="31" autocomplete="new-password" placeholder={keepHint(stored.printer_code, t('secret_unset'))} bind:value={f.printer_code}></div>
      {#if session.password_set}
        <div class="pin wide">
          <span class="k">{t('pin')}</span>
          {#if pin}
            <code title={pin}>{shortPin(pin)}</code>
            <button type="button" class="small sec" onclick={trustReset}>{t('trust_reset')}</button>
          {:else}
            <span class="hint">{t('none')}</span>
          {/if}
        </div>
      {/if}
    </div>
  </div>
{/snippet}

{#snippet savebar(form)}
  <div class="savebar">
    <button type="submit" disabled={busy}>{t('save')}</button>
    {#if msg.text && msg.form === form && !dirty(form)}<span class={['msg', msg.ok ? 'ok' : 'err']}>{msg.text}</span>
    {:else if msg.text && msg.form === form && !msg.ok}<span class="msg err">{msg.text}</span>
    {:else if !firstSetup && dirty(form)}<span class="hint">{t('unsaved')}</span>
    {:else}<span class="hint">{t('secret_keep_hint')}</span>{/if}
  </div>
{/snippet}

{#if firstSetup}
  <section>
    <h2>{t('settings')}</h2>
    <div class="callout first-hint">{t('first_hint')}</div>
    <form onsubmit={(e) => save(e, 'general')}>
      {@render access()}
      {@render wifi()}
      {@render clock()}
      {@render printer()}
      {@render savebar('general')}
    </form>
  </section>
{:else}
  <nav class="subtabs" bind:this={bar} aria-label={t('settings')}>
    {#each settingsTabs as name (name)}
      <a href={'#settings/' + name} class={{ active: sub === name }} aria-current={sub === name ? 'page' : undefined}>
        {t('set_' + name)}{#if dirty(name)}<span class="dot" title={t('unsaved')}></span>{/if}
      </a>
    {/each}
  </nav>

  {#if sub === 'general'}
    <section>
      <h2>{t('set_general')}</h2>
      <form onsubmit={(e) => save(e, 'general')}>
        {@render access()}
        {@render display()}
        {@render clock()}
        {@render savebar('general')}
      </form>
    </section>
  {:else if sub === 'network'}
    <section>
      <h2>{t('set_network')}</h2>
      <form onsubmit={(e) => save(e, 'network')}>
        {@render wifi()}
        {@render savebar('network')}
      </form>
    </section>
  {:else if sub === 'printer'}
    <section>
      <h2>{t('set_printer')}</h2>
      <form onsubmit={(e) => save(e, 'printer')}>
        {@render printer()}
        {@render savebar('printer')}
      </form>
    </section>
    <PrintersPanel />
    <PlugPanel />
    <SlicerPanel />
    <ProfilesPanel />
    <BambuTagPanel />
  {:else if sub === 'scale'}
    <ScalePanel />
    <SpoolTypesPanel />
  {:else if sub === 'light'}
    <LightPanel />
  {:else if sub === 'ha'}
    <HaPanel />
  {:else if sub === 'access'}
    <AccessPanel />
  {:else if sub === 'backup'}
    <Backup firstSetup={false} />
  {:else if sub === 'update'}
    <Update />
  {/if}
{/if}

<style>
  .subtabs { display: flex; flex-wrap: nowrap; gap: 2px; overflow-x: auto; box-shadow: inset 0 -1px 0 var(--line); scrollbar-width: none; min-width: 0; }
  .subtabs a { padding: 8px 14px; color: var(--dim); text-decoration: none; white-space: nowrap; border-bottom: 2px solid transparent; font-size: 14px; }
  .subtabs a:hover { color: var(--fg); }
  .subtabs a:focus-visible { outline-offset: -2px; }
  .subtabs a.active { color: var(--fg); border-bottom-color: var(--acc); }
  .dot { display: inline-block; width: 7px; height: 7px; border-radius: 50%; background: var(--warn); margin-left: 6px; vertical-align: 2px; }
  .pin { display: flex; align-items: center; gap: 8px; flex-wrap: wrap; font-size: 13px; }
  .pin .k { color: var(--dim); }
  .pin code { background: var(--bg); border: 1px solid var(--line); border-radius: 4px; padding: 3px 7px; }
  .fields label:not(.check) { white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .first-hint { margin-bottom: 12px; }
</style>
