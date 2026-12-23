<script>
  // Currency of the prices: only a sign that is shown with them. Saved for all browsers.
  import { onMount } from 'svelte';
  import { t } from '../lib/i18n.svelte.js';
  import { validCurrency } from '../lib/spools.js';
  import { loadViews, saveViews, views } from '../lib/views.svelte.js';

  let msg = $state({ ok: true, text: '' });
  async function save(e) {
    const r = await saveViews(() => ({ currency: validCurrency(e.target.value) }));
    e.target.value = views.currency;
    msg = r.ok ? { ok: true, text: t('saved') } : { ok: false, text: t(r.data.error || 'failed') };
  }
  onMount(loadViews);
</script>

<section>
  <div class="group first">
    <div class="group-head">
      <h3>{t('price_title')}</h3>
      <p class="hint">{t('price_desc')}</p>
    </div>
    <div class="fields">
      <div><label for="currency">{t('currency')}</label><input id="currency" maxlength="5" autocomplete="off" disabled={!views.loaded} value={views.currency} onchange={save}></div>
      <p class="hint wide">{t('currency_hint')}</p>
      {#if msg.text}<p class={['msg wide', msg.ok ? 'ok' : 'err']} role="status">{msg.text}</p>{/if}
    </div>
  </div>
</section>
