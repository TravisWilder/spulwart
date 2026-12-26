<script>
  // Labels through Home Assistant: address of the webhook, the automation to copy, a test. The ID in the
  // address is a secret (whoever knows it can print) and is never returned.
  import { onMount } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { automation, hookUrl, newHookId } from '../lib/labels.js';
  import { labelOrder } from '../lib/labelorder.js';

  let on = $state(false);
  let isSet = $state(false);
  let host = $state('');      // stored address without the ID
  let url = $state('');
  // Kept in this tab until it is stored: after a reload the text must still match what was pasted into Home Assistant.
  const KEEP = 'spulwart-hook';
  function proposed() {
    const kept = sessionStorage.getItem(KEEP) ?? newHookId();
    sessionStorage.setItem(KEEP, kept);
    return kept;
  }
  let id = $state(proposed());
  let known = $state(true);   // the automation shown carries the ID that is (or will be) stored
  let busy = $state(false);
  let msg = $state({ text: '', ok: true });
  let copied = $state('');   // what the button did
  let code;

  async function load() {
    const r = await api('/api/label');
    if (!r.ok) return;
    on = !!r.data.on;
    isSet = !!r.data.url_set;
    host = r.data.host || '';
  }

  async function save(e) {
    e.preventDefault();
    const full = hookUrl(url, known ? id : null);
    if (!full) return;
    busy = true;
    const r = await api('/api/label', { url: full });
    busy = false;
    msg = r.ok ? { text: t('saved'), ok: true } : { text: t(r.data.error || 'failed'), ok: false };
    if (!r.ok) return;
    known = full.endsWith(`/${id}`);
    sessionStorage.removeItem(KEEP);
    url = '';
    await load();
  }

  async function remove() {
    if (!confirm(t('halabel_remove_ask'))) return;
    const r = await api('/api/label', { url: '' });
    msg = r.ok ? { text: t('halabel_removed'), ok: true } : { text: t(r.data.error || 'failed'), ok: false };
    id = proposed();
    known = true;
    await load();
  }

  async function test() {
    busy = true;
    msg = { text: t('halabel_sending'), ok: true };
    const r = await labelOrder('/api/label/test', {});
    busy = false;
    msg = r.error ? { text: t(r.error), ok: false } : { text: t('halabel_test_sent'), ok: true };
  }

  async function copy() {
    copied = '';
    try {
      await navigator.clipboard.writeText(code.textContent);
      copied = t('halabel_copied');
    } catch {   // without HTTPS the browser does not allow it: select the text instead
      getSelection().selectAllChildren(code);
      copied = t('halabel_marked');
    }
  }

  onMount(async () => {
    await load();
    known = !isSet;   // the stored one is not known here
  });
</script>

<section>
  <form onsubmit={save}>
    <div class="group first">
      <div class="group-head">
        <h3>{t('halabel_title')}</h3>
        <p class="hint">{t('halabel_desc')}</p>
        <p class={['state', isSet ? 'ok' : 'dim']}>{t(isSet ? 'halabel_on' : 'halabel_off')}{#if isSet && host}: <span data-private>{host}</span>{/if}</p>
      </div>
      <div class="fields">
        <p class="wide">{t('halabel_step1')}</p>
        <pre class="wide" data-private bind:this={code} aria-label={t('halabel_code')}>{automation(known ? id : t('halabel_your_id'), `Spulwart ${t('label_one')}`, t('halabel_printer'))}</pre>
        <div class="wide actions-row"><button type="button" class="small sec" onclick={copy}>{t('halabel_copy')}</button>
          {#if copied}<span class="hint">{copied}</span>{/if}</div>
        <div class="wide"><label for="label_url">{t('halabel_url')}</label>
          <input id="label_url" maxlength="255" autocomplete="off" autocapitalize="off" spellcheck="false" data-private placeholder={isSet ? t('halabel_new') : '192.0.2.10:8123'} bind:value={url}></div>
        <p class="hint wide">{t(known ? 'halabel_url_hint' : 'halabel_keep')}</p>
      </div>
    </div>
    <div class="savebar">
      <button type="submit" disabled={busy || !url.trim()}>{t('save')}</button>
      {#if isSet}
        <button type="button" class="sec" disabled={busy || !on} onclick={test}>{t('halabel_test')}</button>
        <button type="button" class="sec" disabled={busy} onclick={remove}>{t('halabel_remove')}</button>
      {/if}
      {#if msg.text}<span class={['msg', msg.ok ? 'ok' : 'err']}>{msg.text}</span>{/if}
    </div>
  </form>
</section>

<style>
  .state { margin: 8px 0 2px; font-size: 13px; }
  .state.ok { color: var(--ok); } .state.dim { color: var(--dim); }
  pre { margin: 0; padding: 10px 12px; background: var(--bg); border: 1px solid var(--line); border-radius: 6px; overflow-x: auto; font-size: 12.5px; line-height: 1.45; }
</style>
