<script>
  import { onMount } from 'svelte';
  import { api, upload, downloadPost, today } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import SdFiles from './SdFiles.svelte';
  import SpoolEaseImport from './SpoolEaseImport.svelte';

  let { firstSetup } = $props();

  let sd = $state(null);
  let exp = $state({ a: '', b: '' });
  let imp = $state({ files: undefined, pw: '' });
  let msg = $state({ text: '', ok: true });

  let invFiles = $state();
  let invMode = $state('append');
  let invMsg = $state({ text: '', ok: true, errors: [] });

  onMount(async () => {
    const r = await api('/api/status');
    if (r.ok) sd = r.data.sd;
  });

  const sdText = $derived.by(() => {
    if (!sd) return '–';
    let s = !sd.mounted ? t('sd_none') : sd.last_failed ? t('sd_failed') : sd.pending ? t('sd_pending') : sd.backup_present ? t('sd_ok') : t('sd_nofile');
    if (sd.restored_at_boot) s += ` (${t('sd_restored')})`;
    return s;
  });

  async function exportSettings() {
    if (exp.a !== exp.b) { msg = { text: t('mismatch'), ok: false }; return; }
    msg = { text: t('working'), ok: true };
    const r = await downloadPost('/api/backup/export', { passphrase: exp.a }, `spulwart-settings-${today()}.json`);
    exp = { a: '', b: '' };
    msg = r.ok ? { text: t('export_done'), ok: true } : { text: t(r.data.error || 'failed'), ok: false };
  }

  async function importSettings() {
    const f = imp.files?.[0];
    if (!f || !confirm(t('confirm_import'))) return;
    msg = { text: t('working'), ok: true };
    const r = await api('/api/backup/import', { passphrase: imp.pw, file: await f.text() }, { timeout: 60000 });   // PBKDF2 takes a while
    imp.pw = '';
    msg = r.ok ? { text: t('import_done'), ok: true } : { text: t(r.data.error || 'failed'), ok: false };
  }

  // Make the error reason readable: field errors (err_*), otherwise result codes such as tag_in_use.
  function reasonText(reason) {
    if (reason === 'json') return t('bad_file');
    const k = 'err_' + reason;
    return t(k) !== k ? t(k) : t(reason);
  }

  async function importInventory() {
    const f = invFiles?.[0];
    if (!f) return;
    if (invMode === 'replace' && !confirm(t('confirm_replace'))) return;
    invMsg = { text: t('working'), ok: true, errors: [] };
    const r = await upload(`/api/spools/import?mode=${invMode}`, f);
    if (r.ok) {
      invMsg = { text: t('inv_import_done', { n: r.data.imported, s: r.data.skipped }), ok: true, errors: r.data.errors || [] };
    } else {
      invMsg = { text: `${t('failed')} ${t(r.data.error || String(r.status))}`, ok: false, errors: [] };
    }
  }
</script>

<section>
  <h2>{t('backup')}</h2>
  <div class="callout sd">
    <span class="hint">{t('sd_card')}:</span> <b>{sdText}</b>
    {#if sd?.mounted}<div class="hint">{t('sd_inventory_hint')}</div>{/if}
  </div>

  {#if !firstSetup}
    <div class="group first">
      <div class="group-head">
        <h3>{t('settings_backup')}</h3>
        <p class="hint">{t('export_hint')}</p>
      </div>
      <div class="fields">
        <div><label for="exp_a">{t('passphrase')}</label><input id="exp_a" type="password" autocomplete="new-password" maxlength="128" bind:value={exp.a}></div>
        <div><label for="exp_b">{t('passphrase2')}</label><input id="exp_b" type="password" autocomplete="new-password" maxlength="128" bind:value={exp.b}></div>
        <div class="wide actions-row"><button onclick={exportSettings} disabled={!exp.a}>{t('download')}</button></div>
      </div>
    </div>
  {/if}
  <div class={['group', firstSetup && 'first']}>
    <div class="group-head">
      <h3>{t('settings_restore')}</h3>
      <p class="hint">{t('import_hint')}</p>
    </div>
    <div class="fields">
      <div class="wide"><input type="file" accept=".json,application/json" aria-label={t('settings_restore')} bind:files={imp.files}></div>
      <div><label for="imp_pw">{t('passphrase_file')}</label><input id="imp_pw" type="password" autocomplete="off" maxlength="128" bind:value={imp.pw}></div>
      <div class="wide actions-row"><button class="sec" onclick={importSettings} disabled={!imp.files?.length}>{t('import_btn')}</button></div>
    </div>
  </div>
  {#if msg.text}<div class={['msg', msg.ok ? 'ok' : 'err']}>{msg.text}</div>{/if}
</section>

{#if !firstSetup}
  <section>
    <h2>{t('inventory_backup')}</h2>
    <div class="group first">
      <div class="group-head">
        <h3>{t('export')}</h3>
        <p class="hint">{t('inv_export_hint')}</p>
      </div>
      <div class="fields">
        <div class="wide actions-row"><a class="btn" href="/api/spools/export" download="spulwart-inventory-{today()}.jsonl">{t('download')}</a></div>
      </div>
    </div>
    <div class="group">
      <div class="group-head">
        <h3>{t('import')}</h3>
        <p class="hint">{t('inv_import_hint')}</p>
      </div>
      <div class="fields">
        <div class="wide"><input type="file" accept=".jsonl,.json,.txt" aria-label={t('import')} bind:files={invFiles}></div>
        <div class="wide actions-row">
          <label class="check"><input type="radio" value="append" bind:group={invMode}> {t('mode_append')}</label>
          <label class="check"><input type="radio" value="replace" bind:group={invMode}> {t('mode_replace')}</label>
        </div>
        <div class="wide actions-row"><button class="sec" onclick={importInventory} disabled={!invFiles?.length}>{t('import_btn')}</button></div>
      </div>
    </div>
    {#if invMsg.text}<div class={['msg', invMsg.ok ? 'ok' : 'err']}>{invMsg.text}</div>{/if}
    {#if invMsg.errors.length}
      <ul class="hint">
        {#each invMsg.errors as e, i (i)}
          <li>{e.line ? `${t('line')} ${e.line}: ` : ''}{e.field ? `${t(e.field)} – ` : ''}{reasonText(e.reason)}</li>
        {/each}
      </ul>
    {/if}
  </section>
{/if}

{#if !firstSetup}
  <SpoolEaseImport sdMounted={!!sd?.mounted} />
{/if}

{#if !firstSetup && sd?.mounted}
  <SdFiles />
{/if}

<style>
  .sd { margin-bottom: 8px; }
  .sd .hint:last-child { margin-top: 2px; }
</style>
