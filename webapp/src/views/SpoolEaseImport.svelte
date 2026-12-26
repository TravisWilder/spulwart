<script>
  // Import of a SpoolEase inventory: read, preview, then append.
  import { api, upload, session } from '../lib/api.svelte.js';
  import { fetchSpools } from '../lib/live.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import Swatches from './Swatches.svelte';
  import { convert, toJsonl } from '../lib/spoolease.js';

  let { sdMounted } = $props();

  let files = $state();
  let result = $state(null);   // result of convert()
  let msg = $state({ text: '', ok: true });
  let busy = $state(false);

  const NAMES = { db: 'SPOOLS.DB', dbm: 'SPOOLS.DBM', storcfg: 'STORCFG.JSN' };

  async function sdText(name) {
    try {
      const r = await fetch('/api/sd/file?path=' + encodeURIComponent('/STORE/' + name));
      if (r.status === 401) session.authorized = false;
      return r.ok ? await r.text() : null;
    } catch {
      return null;
    }
  }

  async function prepare(src) {
    result = null;
    if (src.db === null) { msg = { text: t('se_no_db'), ok: false }; return; }
    const r = await fetchSpools();
    if (!r.ok) { msg = { text: `${t('failed')} ${t(r.data.error || String(r.status))}`, ok: false }; return; }
    const labels = { rack: t('se_rack'), bay: t('se_bay'), shelf: t('se_shelf'), position: t('se_position'), container: t('se_container') };
    result = convert({ ...src, existing: r.data.spools, labels });
    msg = result.spools.length ? { text: t('se_preview', { n: result.spools.length, s: result.skipped.length }), ok: true }
                               : { text: t('se_nothing'), ok: true };
  }

  async function fromSd() {
    busy = true;
    msg = { text: t('working'), ok: true };
    const [db, dbm, storcfg] = await Promise.all([sdText(NAMES.db), sdText(NAMES.dbm), sdText(NAMES.storcfg)]);
    await prepare({ db, dbm, storcfg });
    busy = false;
  }

  async function fromFiles() {
    const byName = {};
    for (const f of files || []) byName[f.name.toUpperCase()] = f;
    const read = async (n) => (byName[n] ? await byName[n].text() : null);
    busy = true;
    msg = { text: t('working'), ok: true };
    await prepare({ db: await read(NAMES.db), dbm: await read(NAMES.dbm), storcfg: await read(NAMES.storcfg) });
    busy = false;
  }

  async function run() {
    if (!result?.spools.length) return;
    busy = true;
    msg = { text: t('working'), ok: true };
    const blob = new Blob([toJsonl(result.spools)], { type: 'application/x-ndjson' });
    const r = await upload('/api/spools/import?mode=append', blob);
    busy = false;
    if (r.ok) {
      msg = { text: t('inv_import_done', { n: r.data.imported, s: r.data.skipped + result.skipped.length }), ok: true };
      result = null;
    } else {
      msg = { text: `${t('failed')} ${t(r.data.error || String(r.status))}`, ok: false };
    }
  }

  const remaining = (s) => (s.gross_g >= 0 && s.empty_g >= 0 ? Math.max(0, s.gross_g - s.empty_g) : s.label_g >= 0 ? s.label_g : null);
  const clippedOf = (id) => (result?.clipped || []).filter((c) => c.id === id).map((c) => t(c.field));
</script>

<section>
  <h2>{t('se_title')}</h2>
  <div class="hint">{t('se_hint')}</div>
  {#if sdMounted}
    <div class="row"><button onclick={fromSd} disabled={busy}>{t('se_read_sd')}</button></div>
  {/if}
  <div class="hint" style="margin-top:12px">{t('se_or_files')}</div>
  <div class="row">
    <input type="file" multiple accept=".db,.dbm,.jsn,.DB,.DBM,.JSN" bind:files style="width:auto">
    <button class="sec" onclick={fromFiles} disabled={busy || !files?.length}>{t('se_read_files')}</button>
  </div>

  {#if msg.text}<div class={['msg', msg.ok ? 'ok' : 'err']}>{msg.text}</div>{/if}

  {#if result}
    {#if !result.version_ok}<div class="msg err">{t('se_version')}</div>{/if}
    {#if result.spools.length}
      <div class="table-wrap">
        <table>
          <thead>
            <tr>
              <th>{t('se_source')}</th><th>{t('col_color')}</th><th>{t('col_material')}</th><th>{t('col_brand')}</th>
              <th>{t('col_name')}</th><th class="num">{t('col_remaining')}</th><th>{t('col_location')}</th><th>{t('tag')}</th>
            </tr>
          </thead>
          <tbody>
            {#each result.spools as s, i (i)}
              <tr>
                <td>{s.source_id}</td>
                <td><Swatches spool={s} /></td>
                <td>{s.material}{s.subtype ? ` ${s.subtype}` : ''}</td>
                <td>{s.brand}</td>
                <td>{s.color_name}</td>
                <td class="num">{remaining(s) ?? '–'}</td>
                <td>{s.location}</td>
                <td>{s.tag ? '✓' : ''}{#if clippedOf(s.source_id).length} <span class="hint">({t('se_clipped')}: {clippedOf(s.source_id).join(', ')})</span>{/if}</td>
              </tr>
            {/each}
          </tbody>
        </table>
      </div>
      <div class="row"><button onclick={run} disabled={busy}>{t('se_import', { n: result.spools.length })}</button></div>
    {/if}
    {#if result.skipped.length}
      <ul class="hint">
        {#each result.skipped as k, i (i)}<li>{t('se_source')} {k.id}: {t('se_skip_' + k.reason)}</li>{/each}
      </ul>
    {/if}
  {/if}
</section>
