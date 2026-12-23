<script>
  // Write access to the printer: does it require signed commands (otherwise: Developer Mode)?
  // Plus the user's certificate, key and revocation list (write-only, never returned) and the
  // test whether the printer accepts commands.
  import { untrack } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t, tLink } from '../lib/i18n.svelte.js';
  import { at, printers, setList, several } from '../lib/printers.svelte.js';
  import PrinterSwitch from './PrinterSwitch.svelte';

  let known = $state(false);      // settings read?
  let hasSlicer = $state(false);
  let hasCrl = $state(false);
  let signing = $state(false);
  let need = $state('unknown');   // sign_need of the selected printer: unknown, signed, open
  let link = $state('');
  let trays = $state([]);         // { slot, label } per loaded slot
  let cert = $state('');
  let key = $state('');
  let crl = $state('');
  let editCert = $state(false);
  let editCrl = $state(false);
  let busy = $state(false);
  let testing = $state(false);
  let msg = $state({ where: '', text: '', ok: true });
  let testSlot = $state(null);
  let result = $state({ text: '', cls: 'hint' });
  let settleUntil = 0;

  // After saving, the device reconnects to the printer; only then does /api/status report
  // the write access, and loaded slots again.
  const ready = $derived(signing && link === 'online' && trays.length > 0);
  const waitText = $derived(
    signing && link === 'online' ? t('slicer_notrays')
      : signing && ['offline', 'auth_failed', 'trust_mismatch', 'not_configured'].includes(link) ? `${t('printer')}: ${tLink(link)}`
        : t('slicer_activating'));
  const open = $derived(need === 'open');
  const showForm = $derived(editCert || (!hasSlicer && !open));

  async function loadConfig() {
    const c = await api('/api/config');
    if (!c.ok) return;
    hasSlicer = !!c.data.slicer_set;
    hasCrl = !!c.data.slicer_crl_set;
    known = true;
  }

  function applyStatus(p) {
    signing = !!p.signing;
    need = p.sign_need || 'unknown';
    link = p.link || '';
    const list = [];
    for (const u of p.units || []) {
      const unit = u.id >= 128 ? `AMS HT ${u.id - 127}` : `AMS ${u.id + 1}`;
      for (const tr of u.trays || []) {
        if (tr.loaded) list.push({ slot: tr.slot, label: `${u.id >= 128 ? unit : `${unit}-${tr.id + 1}`} · ${tr.material}` });
      }
    }
    (p.external || []).forEach((tr, i) => { if (tr.loaded) list.push({ slot: tr.slot, label: `${t('ext')} ${i + 1} · ${tr.material}` }); });
    trays = list;
    if (!list.some((x) => x.slot === testSlot)) testSlot = list[0]?.slot ?? null;
  }

  async function loadStatus() {
    if (testing || Date.now() < settleUntil) return;
    if (!known) await loadConfig();
    const s = await api(at('/api/status'), undefined, { timeout: 5000 });
    if (s.ok) setList(s.data.printers);
    if (s.ok && s.data.printer && (s.data.printer.id ?? 0) === printers.id && !testing && Date.now() >= settleUntil) applyStatus(s.data.printer);
  }

  $effect(() => {
    void printers.id;
    return untrack(() => {
      trays = [];   // no longer offer slots of the previously selected printer
      need = 'unknown';
      link = '';
      result = { text: '', cls: 'hint' };
      return poll(loadStatus, 2000);
    });
  });

  // Until the device has closed the old connection, the status still shows the old state.
  function reconnecting() {
    settleUntil = Date.now() + 2000;
    signing = false;
    need = 'unknown';
    link = '';
    trays = [];
    result = { text: '', cls: 'hint' };
  }

  async function send(where, body) {
    busy = true;
    msg = { where, text: '', ok: true };
    const r = await api('/api/printer/slicer', body);
    busy = false;
    if (!r.ok) {
      msg = { where, text: r.data.error === 'invalid_pem' ? t('slicer_bad') : `${t('failed')} ${t(r.data.error || String(r.status))}`, ok: false };
      return false;
    }
    msg = { where, text: t(body.clear ? 'slicer_removed' : 'saved'), ok: true };
    reconnecting();
    await loadConfig();
    return true;
  }

  async function saveCert() {
    if (!cert.includes('BEGIN') || !key.includes('BEGIN') || (crl.trim() && !crl.includes('BEGIN'))) {
      msg = { where: 'cert', text: t('slicer_bad'), ok: false };
      return;
    }
    const body = { cert, key };
    if (crl.trim()) body.crl = crl;
    if (await send('cert', body)) { cert = ''; key = ''; crl = ''; editCert = false; }
  }
  async function saveCrl() {
    if (!crl.includes('BEGIN')) { msg = { where: 'crl', text: t('slicer_bad'), ok: false }; return; }
    if (await send('crl', { crl })) { crl = ''; editCrl = false; }
  }
  async function remove() {
    if (confirm(t('slicer_remove_confirm'))) await send('cert', { clear: true });
  }
  function cancel() {
    cert = ''; key = ''; crl = '';
    editCert = false; editCrl = false;
    msg = { where: '', text: '', ok: true };
  }

  async function test() {
    if (testSlot === null) return;
    testing = true;
    result = { text: t('slicer_testing'), cls: 'hint' };
    result = await runTest();
    testing = false;
  }

  async function runTest() {
    const path = at('/api/status');   // even if the printer is switched during the test
    const b = await api(path);
    if (!b.ok) return { text: `${t('failed')} ${t(b.data.error || String(b.status))}`, cls: 'err' };
    const before = b.data.printer?.cmd_seq || 0;
    const r = await api('/api/printer/ams-filament', { slot: testSlot, echo: true });
    if (!r.ok) return { text: r.data.error === 'offline' ? t('slicer_offline') : `${t('failed')} ${t(r.data.error || String(r.status))}`, cls: 'err' };
    // Wait for the printer's reply (cmd_seq increases).
    for (let i = 0; i < 12; i++) {
      await new Promise((res) => setTimeout(res, 500));
      const p = (await api(path)).data.printer || {};
      if ((p.cmd_seq || 0) === before) continue;
      const text = p.last_cmd_result || '';
      if (text === 'success') return { text: '✓ ' + t('slicer_test_ok'), cls: 'ok' };
      if (/verif/i.test(text)) return { text: `${t('slicer_test_denied')} [${text}]`, cls: 'err' };   // reason and errno stay visible
      return { text: `${p.last_cmd || ''}: ${text}`, cls: 'err' };
    }
    return { text: t('slicer_noreply'), cls: 'err' };
  }
</script>

{#snippet message(where)}
  {#if msg.text && msg.where === where}<div class={['msg', 'wide', msg.ok ? 'ok' : 'err']}>{msg.text}</div>{/if}
{/snippet}

{#snippet crlField(opt)}
  <div class="wide">
    <label for="sl_crl">{t('slicer_crl')}{#if opt}{` (${t('optional')})`}{/if}</label>
    <textarea id="sl_crl" rows="4" bind:value={crl} placeholder="-----BEGIN X509 CRL-----" spellcheck="false" autocomplete="off"></textarea>
  </div>
{/snippet}

<section>
  <h2>{t('slicer_title')}</h2>
  {#if !known}
    <p class="hint">{t('working')}</p>
  {:else}
    <div class="group">
      <div class="group-head">
        <h3>{t('sign_title')}</h3>
        <p class="hint">{t('sign_hint')}</p>
      </div>
      <div class="fields">
        {#if several()}<div class="wide"><PrinterSwitch /></div>{/if}
        <div class="wide" role="status">
          {#if open}<div class="callout ok">{t('sign_open')}</div>
          {:else if need === 'signed'}
            <div class="callout"><b>{t('sign_signed')}</b>{#if !hasSlicer}{' '}{t('sign_ways')}{/if}</div>
          {:else if link === ''}<span class="hint">{t('working')}</span>
          {:else if link === 'online'}<span class="hint">{t('sign_unknown')}</span>
          {:else}<span class="hint">{t('printer')}: {tLink(link)}. {t('sign_later')}</span>{/if}
        </div>
      </div>
    </div>

    <div class="group">
      <div class="group-head">
        <h3>{t('slicer_cert_title')}</h3>
        <p class="hint">{t('slicer_intro')}</p>
      </div>
      <div class="fields">
        {#if hasSlicer && !editCert}
          <div class="wide state">
            <span class="ok">✓ {t('slicer_stored')}</span>
            {#if !signing}<span class="hint">{t('slicer_activating')}</span>{/if}
          </div>
          <div class="wide actions-row">
            <button class="sec" disabled={busy} onclick={() => { cancel(); editCert = true; }}>{t('slicer_replace')}</button>
            <button class="sec" disabled={busy} onclick={remove}>{t('slicer_remove')}</button>
          </div>
        {:else if !showForm}
          <div class="wide state"><span class="hint">{t('sign_not_needed')}</span></div>
          <div class="wide actions-row"><button class="sec" disabled={busy} onclick={() => { cancel(); editCert = true; }}>{t('sign_add_anyway')}</button></div>
        {:else}
          <div class="wide callout warn"><b>{t('risk_title')}:</b> {t('slicer_risk')}</div>
          <div class="wide">
            <label for="sl_cert">{t('slicer_cert')}</label>
            <textarea id="sl_cert" rows="4" bind:value={cert} placeholder="-----BEGIN CERTIFICATE-----" spellcheck="false" autocomplete="off"></textarea>
          </div>
          <div class="wide">
            <label for="sl_key">{t('slicer_key')}</label>
            <textarea id="sl_key" rows="4" bind:value={key} placeholder="-----BEGIN PRIVATE KEY-----" spellcheck="false" autocomplete="off"></textarea>
          </div>
          {#if !hasSlicer}
            {@render crlField(true)}
            <p class="hint wide">{t('slicer_crl_hint')}</p>
          {/if}
          <div class="wide actions-row">
            <button disabled={busy || !cert || !key} onclick={saveCert}>{t('save')}</button>
            {#if editCert}<button class="sec" disabled={busy} onclick={cancel}>{t('cancel')}</button>{/if}
          </div>
        {/if}
        {@render message('cert')}
      </div>
    </div>

    {#if hasSlicer}
      <div class="group">
        <div class="group-head">
          <h3>{t('slicer_crl_title')}</h3>
          <p class="hint">{t('slicer_crl_hint')}</p>
        </div>
        <div class="fields">
          <div class="wide state"><span class={hasCrl ? 'ok' : 'hint'}>{hasCrl ? '✓ ' + t('slicer_crl_stored') : t('slicer_crl_missing')}</span></div>
          {#if editCrl}
            {@render crlField(false)}
            <div class="wide actions-row">
              <button disabled={busy || !crl} onclick={saveCrl}>{t('save')}</button>
              <button class="sec" disabled={busy} onclick={cancel}>{t('cancel')}</button>
            </div>
          {:else}
            <div class="wide actions-row">
              <button class="sec" disabled={busy} onclick={() => { cancel(); editCrl = true; }}>{t(hasCrl ? 'slicer_replace' : 'slicer_crl_add')}</button>
            </div>
          {/if}
          {@render message('crl')}
        </div>
      </div>
    {/if}

    {#if hasSlicer || open}
      <div class="group">
        <div class="group-head">
          <h3>{t('slicer_test_title')}</h3>
          <p class="hint">{t('slicer_test_hint')}</p>
        </div>
        <div class="fields">
          <div class="wide actions-row">
            {#if trays.length}
              <select class="slot" aria-label={t('usage_slot')} bind:value={testSlot} disabled={testing}>
                {#each trays as tr (tr.slot)}<option value={tr.slot}>{tr.label}</option>{/each}
              </select>
            {/if}
            <button disabled={busy || testing || !ready} onclick={test}>{t('slicer_test')}</button>
          </div>
          {#if !ready && !testing}<p class="hint wide">{waitText}</p>
          {:else if result.text}<p class={['wide', result.cls]}>{result.text}</p>{/if}
        </div>
      </div>
    {/if}
  {/if}
</section>

<style>
  textarea { font-family: ui-monospace, monospace; font-size: 12px; }
  .state { display: flex; gap: 12px; align-items: baseline; flex-wrap: wrap; }
  .ok { color: var(--ok); }
  .err { color: var(--bad); }
  .slot { width: auto; min-width: 180px; }
  .fields .msg { margin-top: 0; }
</style>
