<script>
  import Events from './Events.svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { ui, t } from '../lib/i18n.svelte.js';
  import { at, printers, setList } from '../lib/printers.svelte.js';
  import PrinterPanel from './PrinterPanel.svelte';
  import UsagePanel from './UsagePanel.svelte';

  let s = $state(null);

  const fmtDur = (sec) => {
    const h = Math.floor(sec / 3600), m = Math.floor((sec % 3600) / 60);
    return h ? `${h} h ${m} min` : `${m} min`;
  };
  // Uptime: without minutes from one day on.
  const fmtUptime = (sec) => (sec < 86400 ? fmtDur(sec) : t('days_hours', { d: Math.floor(sec / 86400), h: Math.floor((sec % 86400) / 3600) }));
  const fmtSize = (b) => (b < 1048576 ? `${Math.round(b / 1024)} KB` : `${(b / 1048576).toLocaleString(ui.lang, { maximumFractionDigits: 1 })} MB`);
  // The device's time ("2026-01-31 12:34:56", in its time zone) in the format of the language.
  const fmtTime = (s) => {
    const m = /^(\d+)-(\d+)-(\d+) (\d+):(\d+)/.exec(s || '');
    return m ? new Date(+m[1], m[2] - 1, +m[3], +m[4], +m[5]).toLocaleString(ui.lang, { dateStyle: 'medium', timeStyle: 'short' }) : t('time_unset');
  };
  // Signal strength in four steps (dBm).
  const bars = (rssi) => (!rssi ? 0 : rssi >= -58 ? 4 : rssi >= -67 ? 3 : rssi >= -75 ? 2 : 1);
  const signal = $derived(bars(s?.net.rssi));

  async function load() {
    const r = await api(at('/api/status'), undefined, { timeout: 5000 });
    if (!r.ok) return;
    setList(r.data.printers);
    if (!s || (r.data.printer.id ?? 0) === printers.id) s = r.data;   // discard a reply for the previously selected printer
  }

  // Disconnect Wi-Fi and search again; the page comes back by itself afterwards.
  let rejoining = $state(false);
  let rejoinError = $state('');
  async function rejoin() {
    if (!confirm(t('wifi_rejoin_confirm'))) return;
    const r = await api('/api/wifi/reconnect', {});
    rejoinError = r.ok ? '' : t(r.data?.error || 'failed');
    if (!r.ok) return;
    rejoining = true;
    setTimeout(() => (rejoining = false), 12000);
  }

  $effect(() => { void printers.id; return poll(load, 2000); });   // re-read right away when switching
</script>

{#snippet card(icon, name, value, sub, cls = '', priv = '', action = null)}
  <div class="dev">
    <span class={['ico', cls]}>{@render icon()}</span>
    <div class="txt">
      <span class="k">{name}</span>
      <span class="v">{value}</span>
      {#if sub || priv}<span class="s">{sub}{#if priv}{sub ? ' · ' : ''}<span data-private>{priv}</span>{/if}</span>{/if}
    </div>
    {@render action?.()}
  </div>
{/snippet}

{#snippet rejoinButton()}
  <button type="button" class="sec icon rejoin" title={t('wifi_rejoin')} aria-label={t('wifi_rejoin')} disabled={rejoining} onclick={rejoin}>
    <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M13.2 8a5.2 5.2 0 1 1-1.6-3.8M13.4 1.8v3h-3" /></svg>
  </button>
{/snippet}
{#snippet icoWifi()}
  <svg viewBox="0 0 20 20" fill="currentColor" aria-hidden="true">
    {#each [0, 1, 2, 3] as i (i)}<rect x={2 + i * 4.3} y={13 - i * 3.3} width="3" height={4 + i * 3.3} rx="1" opacity={i < signal ? 1 : 0.25} />{/each}
  </svg>
{/snippet}
{#snippet icoNfc()}
  <svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" aria-hidden="true"><path d="M5 7.5a5 5 0 0 1 0 5M8.5 5.2a9 9 0 0 1 0 9.6M12 3a13 13 0 0 1 0 14" /></svg>
{/snippet}
{#snippet icoScale()}
  <svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M4 5.5h12M10 5.5V8" /><rect x="3" y="8" width="14" height="9" rx="2" /><path d="M7.5 14a2.5 2.5 0 0 1 5 0M10 14l1-1.6" /></svg>
{/snippet}
{#snippet icoSpool()}
  <svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.5" aria-hidden="true"><circle cx="10" cy="10" r="7.5" /><circle cx="10" cy="10" r="4.6" opacity=".55" /><circle cx="10" cy="10" r="1.7" /></svg>
{/snippet}

{#if s}
  <section>
    <div class="dhead">
      <h2>{t('st_device')}</h2>
      <span class="badge">{t('version')} {s.device.version}</span>
      <span class="hint when">{t('up_since', { d: fmtUptime(s.device.uptime_s) })} · {fmtTime(s.net.time)}</span>
    </div>
    <div class="devs">
      {@render card(icoWifi, t('wifi'), s.net.rssi ? t('wifi_q' + signal) : '–', s.net.rssi ? [`${s.net.rssi} dBm`, s.net.channel && t('wifi_channel', { n: s.net.channel })].filter(Boolean).join(' · ') : '', signal > 1 ? 'ok' : 'warn', s.net.ip, rejoinButton)}
      {#if s.nfc}
        {@render card(icoNfc, t('nfc'), t('nfc_' + s.nfc.reader), s.nfc.reader === 'ready' ? t('nfc_chip', { fw: s.nfc.firmware }) : s.nfc.reader === 'not_found' && !s.finding ? t('nfc_check') : '',
          s.nfc.reader === 'ready' ? 'ok' : s.nfc.reader === 'not_found' ? 'bad' : '')}
      {/if}
      {#if !s.scale.connected}
        {@render card(icoScale, t('scale'), t('not_connected'), '')}
      {:else if !s.scale.calibrated}
        {@render card(icoScale, t('scale'), t('scale_uncalibrated'), `${t('scale_raw')} ${s.scale.raw}`, 'warn')}
      {:else}
        {@render card(icoScale, t('scale'), `${s.scale.grams} g`, t(s.scale.stable ? 'scale_stable' : 'scale_moving'), 'ok')}
      {/if}
      {#if s.inventory}
        {@render card(icoSpool, t('inventory'), s.inventory.spools === 1 ? t('spools_one') : t('spools_n', { n: s.inventory.spools }),
          t('storage_used', { used: fmtSize(s.inventory.fs_used), total: fmtSize(s.inventory.fs_total) }), 'ok')}
      {/if}
    </div>
    {#if s.finding === 'scale'}   <!-- fine if there is none -->
      <details><summary>{t('diag_scale')}</summary><p class="hint fix">{t('diag_scale_fix')}</p></details>
    {:else if s.finding}
      <div class="callout warn finding" role="status"><b>{t('diag_' + s.finding)}</b><br>{t(`diag_${s.finding}_fix`)}
        {#if s.finding !== 'reader'}<a href="#settings/scale">{t('set_scale')}</a>{/if}</div>
    {/if}
    {#if rejoining}<p class="hint" role="status">{t('wifi_rejoining')}</p>{/if}
    {#if rejoinError}<p class="msg err" role="alert">{t('wifi_rejoin')}: {rejoinError}</p>{/if}
    {#if s.inventory?.weigh}
      <a class="callout warn weigh" href="#overview">⚖ {t('ov_weigh')}: <b>{s.inventory.weigh === 1 ? t('spools_one') : t('spools_n', { n: s.inventory.weigh })}</b></a>
    {/if}
    <details>
      <summary>{t('tech_details')}</summary>
      <dl>
        <dt>{t('memory')}</dt><dd>{fmtSize(s.device.heap_internal)} ({t('memory_min', { m: fmtSize(s.device.heap_internal_min) })})</dd>
        <dt>{t('memory_psram')}</dt><dd>{fmtSize(s.device.heap_psram)}</dd>
        {#if !s.device.slots?.length}<dt>{t('partition')}</dt><dd>{s.device.partition}</dd>{/if}
        <dt>ESP-IDF</dt><dd>{s.device.idf}</dd>
        <dt>{t('hostname')}</dt><dd data-private>{s.net.hostname}.local</dd>
        <dt>{t('ssid')}</dt><dd data-private>{s.net.ssid}</dd>
      </dl>
      {#if s.device.slots?.length}
        <h3 class="fw">{t('fw_slots')}</h3>
        <ul class="slots">
          {#each s.device.slots as x (x.label)}
            <li class={{ on: x.state === 'active' }}>
              <span class="mono">{x.label}</span><b>{x.version || '–'}</b>
              <span class={['badge', { active: 'acc', failed: 'bad', broken: 'warn' }[x.state]]}>{t('fw_state_' + x.state)}</span>
            </li>
          {/each}
        </ul>
        <p class="hint fix">{t('fw_slots_hint')}</p>
      {/if}
    </details>
  </section>

  <PrinterPanel {s} reload={load} />
  <UsagePanel />
  <Events />
{:else}
  <section class="hint">{t('working')}</section>
{/if}

<style>
  .finding { margin-top: 10px; }
  .fix { margin: 6px 0 0; }
  h3.fw { margin: 14px 0 6px; font-size: 14px; }
  .slots { list-style: none; margin: 0; padding: 0; display: flex; flex-wrap: wrap; gap: 8px; }
  .slots li { display: flex; align-items: center; gap: 10px; border: 1px solid var(--line); border-radius: 8px; padding: 7px 12px; color: var(--dim); font-size: 14px; }
  .slots li.on { border-color: var(--acc); color: var(--fg); }
  .slots b { font-variant-numeric: tabular-nums; }
  .mono { font-family: ui-monospace, SFMono-Regular, Menlo, monospace; font-variant-numeric: tabular-nums; }
  .dhead { display: flex; align-items: center; gap: 6px 10px; flex-wrap: wrap; margin-bottom: 12px; }
  .dhead h2 { margin: 0; }
  .when { margin-left: auto; font-variant-numeric: tabular-nums; }
  .devs { display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 10px; }
  .dev { display: flex; gap: 12px; align-items: center; border: 1px solid var(--line); border-radius: 8px; padding: 12px; background: var(--tint); min-width: 0; }
  .ico { flex: none; width: 38px; height: 38px; border-radius: 10px; display: grid; place-items: center; color: var(--dim); background: var(--hover); }
  .ico svg { width: 21px; height: 21px; }
  .ico.ok { color: var(--acc); background: color-mix(in srgb, var(--acc) 12%, transparent); }
  .ico.warn { color: var(--warn); background: color-mix(in srgb, var(--warn) 12%, transparent); }
  .ico.bad { color: var(--bad); background: color-mix(in srgb, var(--bad) 12%, transparent); }
  .txt { min-width: 0; line-height: 1.35; }
  .rejoin { margin-left: auto; flex: none; }
  .txt > span { display: block; }
  .txt .k, .txt .s { color: var(--dim); font-size: 12px; }
  .txt .v { font-size: 17px; font-weight: 600; font-variant-numeric: tabular-nums; }
  .txt .v::first-letter { text-transform: uppercase; }
  .txt .s { font-variant-numeric: tabular-nums; }
  a.weigh { display: block; margin-top: 10px; text-decoration: none; color: inherit; }
  a.weigh b { color: var(--warn); }
  details { margin-top: 12px; font-size: 13px; }
  summary { color: var(--dim); cursor: pointer; width: fit-content; }
  summary:hover { color: var(--fg); }
  summary:focus-visible { outline: 2px solid var(--acc); outline-offset: 2px; border-radius: 3px; }
  dl { display: grid; grid-template-columns: max-content 1fr; gap: 4px 20px; margin: 8px 0 0; }
  dt { color: var(--dim); } dd { margin: 0; font-variant-numeric: tabular-nums; overflow-wrap: anywhere; }
  @media (max-width: 900px) { .devs { grid-template-columns: repeat(2, minmax(0, 1fr)); } }
  @media (max-width: 700px) {
    .when { margin-left: 0; flex-basis: 100%; }
    .dev { flex-direction: column; align-items: flex-start; gap: 8px; position: relative; }
    .rejoin { position: absolute; top: 12px; right: 12px; }
  }
</style>
