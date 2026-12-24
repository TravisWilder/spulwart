<script>
  import { onMount } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  // Scale: weight, tare, calibration with a check at the end, automatic capture with the question
  // about a weight that does not fit, undo, bag.
  let sc = $state(null);
  let refG = $state('');
  let msg = $state({ ok: true, text: '' });
  let busy = $state(false);
  let opt = $state(null);        // bag and margin as entered, null = as stored
  let calRef = $state(0);        // reference weight just calibrated with: third step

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
  const zero = () => { calRef = 0; return call('/api/scale/calibrate', { step: 'zero' }, 'scale_zero_ok'); };
  const answer = (what) => call('/api/scale/answer', { do: what }, '');
  const last = (what, okText) => call('/api/scale/last', { do: what }, okText);
  const shown = $derived(opt ?? { bag: sc?.bag_g || '', margin: sc?.margin_g ?? 15 });
  const change = (field, value) => { opt = { ...shown, [field]: value }; };
  // From the scale: the bag lies on it alone.
  const bagFromScale = $derived(sc?.calibrated && sc.stable && !sc.ask && sc.grams >= 1 && sc.grams <= 500 ? sc.grams : 0);
  async function saveOpt() {
    const body = { bag_g: Math.round(Number(shown.bag) || 0), margin_g: Math.round(Number(shown.margin) || 0) };
    if (body.bag_g < 0 || body.bag_g > 1000 || (body.margin_g !== 0 && (body.margin_g < 5 || body.margin_g > 200))) {
      msg = { ok: false, text: t('scale_err_options') };
      return;
    }
    if (await call('/api/scale/options', body, 'scale_options_ok')) opt = null;
  }
  async function ref() {
    const g = Number(refG);
    if (!(g >= 10 && g <= 20000)) { msg = { ok: false, text: t('scale_err_implausible') }; return; }
    if (await call('/api/scale/calibrate', { step: 'ref', grams: g }, 'scale_cal_ok')) { refG = ''; calRef = Math.round(g); }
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
        {#if sc.ask}
          <div class="callout warn wide" role="alert">
            <p>{t(sc.ask.kind === 'light' ? 'scale_ask_light' : 'scale_ask_heavy', { id: sc.ask.spool, g: sc.ask.grams, e: sc.ask.expected ?? '', d: sc.ask.grams - (sc.ask.expected ?? 0) })}</p>
            <div class="actions-row">
              {#if sc.ask.kind === 'light'}
                <button disabled={busy} onclick={() => answer('drop')}>{t('scale_ask_drop')}</button>
              {:else}
                {#if sc.bag_g > 0 && sc.ask.grams > sc.bag_g}<button disabled={busy} onclick={() => answer('bag')}>{t('scale_ask_bag', { g: sc.bag_g })}</button>{/if}
                <button class="sec" disabled={busy} onclick={() => answer('other')}>{t('scale_ask_drop')}</button>
              {/if}
              <button class="sec" disabled={busy} onclick={() => answer('save')}>{t('scale_ask_save')}</button>
            </div>
          </div>
        {/if}
        {#if sc.last?.first}
          {const first = $derived(sc.last.first)}
          <div class="callout wide" role="alert">
            <p>{t(first.full ? 'scale_first_ask' : 'scale_first_take', { id: sc.last.spool, g: sc.last.grams })}</p>
            <div class="actions-row">
              {#if first.full}<button disabled={busy} onclick={() => last('full', 'scale_first_ok')}>{t('scale_first_full', { g: first.full })}</button>{/if}
              {#if first.usual}<button class={{ sec: first.full }} disabled={busy} onclick={() => last('usual', 'scale_first_ok')}>{t(first.estimated ? 'scale_first_est' : 'scale_first_usual', { g: first.usual })}</button>{/if}
              <button class="sec" disabled={busy} onclick={() => last('later', '')}>{t('scale_first_later')}</button>
            </div>
          </div>
        {/if}
        {#if sc.last}
          <div class="wide actions-row last">
            <span>{t('scale_last', { id: sc.last.spool, g: sc.last.grams })}{#if sc.last.before !== undefined && sc.last.rest !== undefined && !sc.last.empty}<span class="hint">{' · ' + t('scale_last_rest', { b: sc.last.before, r: sc.last.rest })}</span>{/if}</span>
            {#if sc.last.undo}
              <button class="small sec" disabled={busy} onclick={() => last('undo', 'scale_undone')}>{t('scale_undo')}</button>
              {#if sc.bag_g > 0 && !sc.last.bag && sc.last.grams > sc.bag_g}<button class="small sec" disabled={busy} onclick={() => last('bag', 'scale_bag_ok')}>{t('scale_bag_sub')}</button>{/if}
            {/if}
          </div>
        {/if}
      </div>
    </div>

    <div class="group">
      <div class="group-head">
        <h3>{t('scale_check_title')}</h3>
        <p class="hint">{t('scale_check_hint')}</p>
      </div>
      <div class="fields">
        <div>
          <label for="scale_margin">{t('scale_margin')}</label>
          <input id="scale_margin" type="number" min="0" max="200" step="1" value={shown.margin} oninput={(e) => change('margin', e.target.value)}>
          <span class="hint">{t('scale_margin_hint')}</span>
        </div>
        <div>
          <label for="scale_bag">{t('scale_bag')}</label>
          <div class="actions-row">
            <input id="scale_bag" type="number" min="0" max="1000" step="1" placeholder="0" value={shown.bag} oninput={(e) => change('bag', e.target.value)}>
            {#if bagFromScale}<button type="button" class="small sec" onclick={() => change('bag', bagFromScale)}>{t('scale_bag_take', { g: bagFromScale })}</button>{/if}
          </div>
          <span class="hint">{t('scale_bag_hint')}</span>
        </div>
        <div class="wide actions-row"><button disabled={busy || !opt} onclick={saveOpt}>{t('save')}</button></div>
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
          {#if calRef && sc.calibrated}
            <li>
              <span>{t('scale_step3', { g: calRef })}</span>
              <div class="actions-row">
                <b class={sc.stable && Math.abs(sc.grams - calRef) <= Math.max(2, calRef * 0.005) ? 'ok' : ''}>{sc.grams} g</b>
                <button class="sec" onclick={() => { calRef = 0; msg = { ok: true, text: '' }; }}>{t('scale_fits')}</button>
              </div>
            </li>
          {/if}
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
  .steps input, #scale_bag { width: 110px; }
  .steps b { font-variant-numeric: tabular-nums; }
  .callout p { margin: 0 0 8px; }
  .last { align-items: baseline; }
</style>
