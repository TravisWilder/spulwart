<script>
  // Further printers besides the first: add, edit, remove. The access code is
  // write-only, the device never returns it.
  import { onMount } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { withPrinter } from '../lib/printers.js';

  let data = $state(null);
  let edit = $state(null);     // form, no id = new
  let busy = $state(false);
  let msg = $state({ text: '', ok: true });

  const more = $derived((data?.printers ?? []).filter((p) => p.id > 0));
  const full = $derived(data ? more.length >= data.max - 1 : false);
  const shortPin = (p) => (p.length > 20 ? `${p.slice(0, 8)}…${p.slice(-8)}` : p);

  async function load() {
    const r = await api('/api/printers');
    if (r.ok) data = r.data;
    else msg = { text: t(r.data.error || 'failed'), ok: false };
  }

  function open(p) {
    msg = { text: '', ok: true };
    edit = p ? { id: p.id, name: p.name, host: p.host, serial: p.serial, code: '', code_set: p.code_set } : { name: '', host: '', serial: '', code: '', code_set: false };
  }

  async function save(e) {
    e.preventDefault();
    const body = { name: edit.name.trim(), host: edit.host.trim(), serial: edit.serial.trim() };
    if (edit.id !== undefined) body.id = edit.id;
    if (edit.code) body.code = edit.code;
    busy = true;
    const r = await api('/api/printers/save', body);
    busy = false;
    if (!r.ok) { msg = { text: t(r.data.error || 'failed'), ok: false }; return; }
    edit = null;
    msg = { text: t('saved'), ok: true };
    await load();
  }

  async function remove(p) {
    if (!confirm(t('printer_remove_ask', { n: p.name || p.host }))) return;
    const r = await api('/api/printers/delete', { id: p.id });
    msg = r.ok ? { text: t('printer_removed'), ok: true } : { text: t(r.data.error || 'failed'), ok: false };
    await load();
  }

  async function trustReset(p) {
    if (!confirm(t('confirm_trust'))) return;
    await api(withPrinter('/api/printer/trust-reset', p.id), {});
    await load();
  }

  onMount(load);
</script>

<section>
  <h2>{t('printers_more')}</h2>
  <div class="group">
    <div class="group-head">
      <p class="hint">{t('printers_more_desc', { n: data?.max ?? 3 })}</p>
    </div>
    <div>
      {#if more.length}
        <ul>
          {#each more as p (p.id)}
            <li>
              <span class="txt">
                <b>{p.name || `${t('printer')} ${p.id + 1}`}</b> <span class="badge">P{p.id + 1}</span>
                <span class="hint" data-private>{p.host}</span>
                {#if p.pin}<span class="hint">{t('pin')} <code title={p.pin}>{shortPin(p.pin)}</code> <button type="button" class="small sec" onclick={() => trustReset(p)}>{t('trust_reset')}</button></span>{/if}
              </span>
              <span class="acts">
                <button type="button" class="small sec" onclick={() => open(p)}>{t('edit')}</button>
                <button type="button" class="small sec" onclick={() => remove(p)}>{t('printer_remove')}</button>
              </span>
            </li>
          {/each}
        </ul>
      {/if}
      {#if edit}
        <form onsubmit={save}>
          <div class="fields">
            <div><label for="p_name">{t('printer_name')}</label><input id="p_name" maxlength="31" autocomplete="off" bind:value={edit.name}></div>
            <div><label for="p_host">{t('printer_host')}</label><input id="p_host" required maxlength="63" autocomplete="off" bind:value={edit.host}></div>
            <div><label for="p_serial">{t('printer_serial')}</label><input id="p_serial" required maxlength="31" autocomplete="off" bind:value={edit.serial}></div>
            <div><label for="p_code">{t('printer_code')}</label><input id="p_code" type="password" required={!edit.code_set} maxlength="31" autocomplete="new-password" placeholder={edit.code_set ? `•••••••• ${t('secret_kept')}` : ''} bind:value={edit.code}></div>
          </div>
          <div class="row">
            <button type="submit" disabled={busy}>{t('printer_save')}</button>
            <button type="button" class="sec" onclick={() => { edit = null; msg = { text: '', ok: true }; }}>{t('cancel')}</button>
          </div>
        </form>
      {:else if data && !full}
        <button type="button" class="sec" onclick={() => open(null)}>{t('printer_add')}</button>
      {/if}
      {#if msg.text}<div class={['msg', msg.ok ? 'ok' : 'err']} role="status">{msg.text}</div>{/if}
    </div>
  </div>
</section>

<style>
  ul { list-style: none; margin: 0 0 12px; padding: 0; }
  li { display: flex; gap: 10px; align-items: flex-start; justify-content: space-between; flex-wrap: wrap; padding: 8px 0; border-bottom: 1px solid var(--line); }
  .txt { min-width: 0; }
  .txt > .hint { display: block; overflow-wrap: anywhere; margin-top: 3px; }
  .acts { display: flex; gap: 6px; }
</style>
