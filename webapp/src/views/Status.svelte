<script>
  import Events from './Events.svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { fmt, ui, t, tLink, tJob } from '../lib/i18n.svelte.js';
  import { leftText } from '../lib/dry.js';
  import { finishText } from '../lib/jobctl.js';
  import { at, printers, setList } from '../lib/printers.svelte.js';
  import AutoDry from './AutoDry.svelte';
  import DryDialog from './DryDialog.svelte';
  import JobControl from './JobControl.svelte';
  import PlugControl from './PlugControl.svelte';
  import PrinterSwitch from './PrinterSwitch.svelte';
  import SlotDialog from './SlotDialog.svelte';
  import { textColor } from '../lib/slots.js';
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
  const unitName = (id) => (id >= 128 ? `AMS HT ${id - 127}` : `AMS ${id + 1}`);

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

  // Tap a slot: view, assign or change the spool.
  let slot = $state(null);
  let slotMsg = $state({ kind: '', text: '' });
  function openSlot(tr) {
    slotMsg = { kind: '', text: '' };
    slot = { id: tr.slot, name: tr.name };
  }
  function slotDone(msg) {
    slotMsg = msg.text ? { ...msg, text: `${slot.name}: ${msg.text}` } : msg;
    load();
  }

  let dryUnit = $state(null);   // identifier of the AMS whose drying dialog is open

  $effect(() => { void printers.id; return poll(load, 2000); });   // re-read right away when switching

  const finish = $derived(s ? finishText(s.printer.finish, s.net.time, ui.lang) : '');
  const active = $derived(s ? ['RUNNING', 'PAUSE', 'PREPARE'].includes(s.printer.job_state) : false);
  // Messages only while the printer is connected (otherwise outdated); most severe first.
  const rank = { fatal: 0, serious: 1, common: 2, unknown: 3, info: 4 };
  const hms = $derived(s && s.printer.link === 'online' ? [...(s.printer.hms || [])].sort((a, b) => rank[a.level] - rank[b.level]) : []);
  const hmsErr = $derived(s && s.printer.link === 'online' ? s.printer.print_error : '');
  // Colors as on the printer: red only for errors, orange for warnings.
  const hmsClass = (l) => (l === 'fatal' ? 'bad' : l === 'serious' ? 'warn' : '');
</script>

{#snippet trayBox(tr)}
  {const active = $derived(tr.slot === s.printer.active_slot)}
  {const nozzles = $derived(['left', 'right'].filter((n) => s.printer.loaded?.[n] === tr.slot))}
  <button type="button" class={['tray', !tr.loaded && 'empty', active && 'active']} title={active ? t('ams_active') : t('slot_open')}
    style={tr.loaded ? `background:${tr.color};color:${textColor(tr.color)}` : ''} onclick={() => openSlot(tr)}>
    <span class="sr">{tr.name}: </span>
    <span>{tr.loaded ? tr.material : t(tr.present ? 'ams_unset' : 'empty')}</span>
    {#if tr.spool_id}<b>#{tr.spool_id}</b>{/if}
    {#if tr.spool_g !== undefined}<span class="g">{tr.spool_g} g</span>
    {:else if tr.remain_pct !== undefined}<span class="g">{tr.remain_pct} %</span>{/if}
    {#if nozzles.length}<span class="nozzles">{#each nozzles as n (n)}<i title={t('nozzle_side', { side: t('nozzle_' + n) })}>{t(n === 'right' ? 'nozzle_r' : 'nozzle_l')}</i>{/each}</span>{/if}
  </button>
{/snippet}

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
      <h2>{t('device')}</h2>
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
    </details>
  </section>

  <section>
    <PrinterSwitch />
    <div class="ptitle">
      <h2>{s.printer.name || t('printer')}</h2>
      <span class={['badge', s.printer.link === 'online' ? 'acc' : 'warn']}>{tLink(s.printer.link)}</span>
    </div>
    {#if hms.length || hmsErr}
      <div class={['callout', 'hms', hms.length ? hmsClass(hms[0].level) : 'warn']} role="status">
        <b>{t('hms_title')}</b> <span class="hint">· {t('hms_describe_hint')}</span>
        <ul>
          {#each hms as h (h.code)}
            <li>
              <span class={['badge', hmsClass(h.level)]}>{t('hms_' + h.level)}</span>
              <span class="what">
                <a class="mono" href={h.url} target="_blank" rel="noopener noreferrer" title={t('hms_describe_title')}>{h.code} ↗</a>
                {#if h.where}<span class="hint">{h.where}</span>{/if}
              </span>
            </li>
          {/each}
          {#if hmsErr}<li class="err">{t('print_error')} <span class="mono">{hmsErr}</span></li>{/if}
        </ul>
      </div>
    {/if}
    {#if s.printer.short?.length}
      <div class={['callout', 'hms', s.printer.short.some((x) => !x.refill) && 'warn']} role="status">
        <b>{t('short_title')}</b>
        {#each s.printer.short as x (x.spool)}
          <div>{t(x.refill ? 'short_refill' : 'short_line', { id: x.spool, w: x.where, g: x.missing_g, r: x.reserve_g })}
            {#if !x.refill}{#if x.reserve_g > 0}{t('short_reserve', { r: x.reserve_g })}{' '}{/if}{t('short_hint')}{/if}</div>
        {/each}
      </div>
    {/if}
    {#if s.printer.plug}{#key s.printer.id}<PlugControl printer={s.printer} reload={load} />{/key}{/if}
    {#each s.printer.ht_plugs ?? [] as ht (`${s.printer.id} ${ht.unit}`)}<PlugControl printer={s.printer} {ht} name={unitName(ht.unit)} reload={load} />{/each}
    {#if s.printer.job_state}
      <div class="job">
        <div class="job-line">
          <b>{tJob(s.printer.job_state)}</b>
          <span class="job-name" data-private>{s.printer.job_name}</span>
          {#if active && s.printer.percent >= 0}<span class="job-pct">{s.printer.percent} %</span>{/if}
        </div>
        {#if active && s.printer.percent >= 0}
          <span class="meter"><span style="width:{Math.min(100, s.printer.percent)}%"></span></span>
        {/if}
        <div class="hint job-meta">
          {#if active && s.printer.layer >= 0 && s.printer.total_layers > 0}{t('layer')} {s.printer.layer} / {s.printer.total_layers}{/if}
          {#if active && s.printer.remaining_min >= 0} · {t('remaining')} {fmtDur(s.printer.remaining_min * 60)}{/if}
          {#if active && finish} · {t('finish_at', { t: finish })}{/if}
        </div>
        {#key s.printer.id}<JobControl printer={s.printer} reload={load} />{/key}
      </div>
    {/if}
    {#key s.printer.id}<AutoDry printer={s.printer} {unitName} reload={load} />{/key}
    <div class="units">
      {#each s.printer.units as u (u.id)}
        <div class="unit">
          <div class="unit-head">
            <b>{unitName(u.id)}</b>
            <span class="hint">
              {[u.temp_c !== undefined ? fmt(u.temp_c, 1) + ' °C' : '', u.humidity_pct !== undefined ? u.humidity_pct + ' %' : (u.humidity_level !== undefined ? 'H' + u.humidity_level : '')].filter(Boolean).join(' · ')}
            </span>
            {#if u.dry && s.printer.link === 'online'}
              <button type="button" class={['sec', 'small', 'dry', u.dry.left_min && 'on']} title={t('dry_open', { u: unitName(u.id) })} onclick={() => (dryUnit = u.id)}>
                <svg viewBox="0 0 16 16" fill="currentColor" aria-hidden="true"><path d="M8 1.5c2.4 3 4.4 5.5 4.4 8.1a4.4 4.4 0 0 1-8.8 0C3.6 7 5.6 4.5 8 1.5z"/></svg>
                {u.dry.left_min ? t('dry_left', { t: leftText(u.dry.left_min) }) : t('dry')}
              </button>
            {/if}
          </div>
          <div class="trays">{#each u.trays as tr (tr.id)}{@render trayBox(tr)}{/each}</div>
        </div>
      {/each}
      {#if s.printer.external.length}
        <div class="unit">
          <div class="unit-head"><b>{t('external')}</b></div>
          <div class="trays">{#each s.printer.external as tr (tr.id)}{@render trayBox(tr)}{/each}</div>
        </div>
      {/if}
    </div>
    {#if s.printer.units.length || s.printer.external.length}<p class="hint tap">{t('slot_tap')}</p>{/if}
    {#if slotMsg.text}<p class={['msg', slotMsg.kind]} role="status">{slotMsg.text}</p>{/if}
    <p class="hint conn">
      {t('reports')}: {s.printer.reports} · {t('link_stats')}: {s.printer.connects} / {s.printer.disconnects} / {s.printer.heartbeat_acks}{#if s.printer.last_error}{' · '}<span data-private>{s.printer.last_error}</span>{/if}
    </p>
  </section>
  {#if slot}{#key slot.id}<SlotDialog slot={slot.id} name={slot.name} ondone={slotDone} onclose={() => (slot = null)} />{/key}{/if}
  {#if dryUnit !== null}
    {#key dryUnit}<DryDialog printer={s.printer} unit={s.printer.units.find((u) => u.id === dryUnit)} name={unitName(dryUnit)} reload={load} onclose={() => (dryUnit = null)} />{/key}
  {/if}
  <UsagePanel />
  <Events />
{:else}
  <section class="hint">{t('working')}</section>
{/if}

<style>
  .ptitle { display: flex; align-items: center; gap: 10px; margin-bottom: 10px; }
  .ptitle h2 { margin: 0; }
  .job { border: 1px solid var(--line); border-radius: 6px; padding: 8px 10px; margin-bottom: 12px; background: var(--tint); }
  .job-line { display: flex; gap: 8px; align-items: baseline; flex-wrap: wrap; }
  .job-name { flex: 1; min-width: 0; overflow-wrap: anywhere; }
  .job-pct { font-variant-numeric: tabular-nums; font-weight: 600; }
  .job .meter { height: 6px; margin: 6px 0 4px; }
  .job-meta { font-variant-numeric: tabular-nums; }
  .units { grid-template-columns: repeat(auto-fill, minmax(300px, 1fr)); margin-top: 0; gap: 10px; }
  .unit { padding: 8px 10px; }
  .unit-head { display: flex; flex-wrap: wrap; gap: 4px 8px; align-items: center; margin-bottom: 6px; }
  .dry { margin-left: auto; display: inline-flex; align-items: center; gap: 5px; white-space: nowrap; font-variant-numeric: tabular-nums; }
  .dry svg { width: 12px; height: 12px; color: var(--acc); }
  .dry.on, .dry.on svg { color: var(--warn); }
  .conn { margin: 10px 0 0; }
  .tap { margin: 8px 0 0; }
  .nozzles { position: absolute; top: -6px; right: -5px; display: flex; gap: 2px; }
  .nozzles i { font: 700 11px/16px system-ui, sans-serif; width: 16px; height: 16px; border-radius: 50%; background: var(--fg); color: var(--bg); }
  .finding { margin-top: 10px; }
  .fix { margin: 6px 0 0; }
  h3.fw { margin: 14px 0 6px; font-size: 14px; }
  .slots { list-style: none; margin: 0; padding: 0; display: flex; flex-wrap: wrap; gap: 8px; }
  .slots li { display: flex; align-items: center; gap: 10px; border: 1px solid var(--line); border-radius: 8px; padding: 7px 12px; color: var(--dim); font-size: 14px; }
  .slots li.on { border-color: var(--acc); color: var(--fg); }
  .slots b { font-variant-numeric: tabular-nums; }
  .unit .tray { position: relative; display: flex; flex-direction: column; align-items: center; justify-content: center; min-height: 66px; padding: 4px 2px; line-height: 1.35; min-width: 0; }
  .tray.empty { background: transparent; }
  .tray .g { font-variant-numeric: tabular-nums; white-space: nowrap; }
  .sr { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); }
  .hms { margin-bottom: 12px; }
  .hms ul { list-style: none; margin: 6px 0 0; padding: 0; display: grid; grid-template-columns: auto 1fr; gap: 4px 10px; align-items: baseline; }
  .hms li { display: contents; }
  .hms li.err { display: block; grid-column: 1 / -1; }
  .hms .badge { justify-self: start; }
  .hms .what { display: flex; gap: 8px; align-items: baseline; flex-wrap: wrap; }
  .hms a { white-space: nowrap; text-underline-offset: 3px; }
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
