<script>
  import { onMount } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  // Scale: weight, tare, two-step calibration, automatic capture.
  let sc = $state(null);
  let refG = $state('');
  let msg = $state({ ok: true, text: '' });
  let busy = $state(false);

  async function load() {
    const r = await api('/api/scale', undefined, { timeout: 4000 });
    if (r.ok) sc = r.data;
  }
  onMount(() => poll(load, 1000));

  async function call(path, body, okText) {
    busy = true;
    const r = await api(path, body);
    busy = false;
    msg = r.ok ? { ok: true, text: okText ? t(okText) : '' } : { ok: false, text: t('scale_err_' + (r.data.error || 'failed')) };
    await load();
    return r.ok;
  }
  const tare = () => call('/api/scale/tare', {}, 'scale_tared');
  const zero = () => call('/api/scale/calibrate', { step: 'zero' }, 'scale_zero_ok');
  async function ref() {
    const g = Number(refG);
    if (!(g >= 10 && g <= 20000)) { msg = { ok: false, text: t('scale_err_implausible') }; return; }
    if (await call('/api/scale/calibrate', { step: 'ref', grams: g }, 'scale_cal_ok')) refG = '';
  }
  async function clearCal() {
    if (!confirm(t('scale_clear_confirm'))) return;
    await call('/api/scale/calibrate', { step: 'clear' }, '');
  }
  const setAuto = (on) => call('/api/scale/auto', { on }, '');
</script>

<section>
  <h2>{t('scale')}</h2>
  {#if !sc}
    <p class="hint">{t('working')}</p>
  {:else if !sc.connected}
    <p class="hint">{t('scale_not_connected_hint')}</p>
  {:else}
    <div class="group">
      <div class="group-head">
        <h3>{t('scale_weight')}</h3>
        <p class="hint diag">{t('scale_raw')} {sc.raw}{#if sc.rate}{` · ${sc.rate} ${t('scale_rate')}`}{/if}</p>
      </div>
      <div class="fields">
        <div class="wide weight">
          {#if sc.calibrated}
            <span class="big">{sc.grams} g</span>
            <span class={['hint', sc.stable ? 'ok' : '']}>{sc.stable ? t('scale_stable') : t('scale_moving')}</span>
            <button class="sec tare" disabled={busy} onclick={tare}>{t('scale_tare')}</button>
          {:else}
            <span class="hint">{t('scale_uncalibrated')}</span>
          {/if}
        </div>
      </div>
    </div>

    <div class="group">
      <div class="group-head">
        <h3>{t('scale_auto_title')}</h3>
        <p class="hint">{t('scale_auto_hint')}</p>
      </div>
      <div class="fields">
        <label class="check wide"><input type="checkbox" checked={sc.auto} onchange={(e) => setAuto(e.target.checked)}> {t('scale_auto')}</label>
      </div>
    </div>

    <div class="group">
      <div class="group-head">
        <h3>{t('scale_calibration')}</h3>
        <p class="hint">{t('scale_cal_hint')}</p>
      </div>
      <div class="fields">
        <ol class="steps wide">
          <li>
            <span>{t('scale_step1')}</span>
            <div class="actions-row">
              <button class="sec" disabled={busy} onclick={zero}>{t('scale_set_zero')}</button>
              {#if sc.cal_zero_set}<span class="hint ok">✓</span>{/if}
            </div>
          </li>
          <li>
            <span>{t('scale_step2')}</span>
            <div class="actions-row">
              <input type="number" min="10" max="20000" step="0.1" placeholder="g" aria-label={t('scale_ref_g')} bind:value={refG} disabled={!sc.cal_zero_set}>
              <button class="sec" disabled={busy || !sc.cal_zero_set || refG === ''} onclick={ref}>{t('scale_calibrate')}</button>
            </div>
          </li>
        </ol>
        {#if sc.calibrated}<div class="wide actions-row"><button class="small sec" disabled={busy} onclick={clearCal}>{t('scale_clear')}</button></div>{/if}
      </div>
    </div>
  {/if}
  {#if msg.text}<div class={['msg', msg.ok ? 'ok' : 'err']}>{msg.text}</div>{/if}
</section>

<style>
  .weight { display: flex; align-items: baseline; gap: 12px; flex-wrap: wrap; }
  .big { font-size: 32px; font-weight: 600; line-height: 1.1; font-variant-numeric: tabular-nums; }
  .tare { margin-left: auto; }
  .diag { font-variant-numeric: tabular-nums; }
  .ok { color: var(--ok); }
  .steps { padding-left: 20px; margin: 0; display: grid; gap: 12px; }
  .steps .actions-row { margin-top: 6px; }
  .steps input { width: 110px; }
</style>
