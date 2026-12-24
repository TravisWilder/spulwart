<script>
  // Automatic drying of one printer: switch, target humidity per AMS, and the schedule.
  import { onMount } from 'svelte';
  import { api, poll, session } from '../lib/api.svelte.js';
  import { GOALS, MARGINS, fromClock, planProblem, toClock } from '../lib/autodry.js';
  import { t, ui } from '../lib/i18n.svelte.js';

  let { printer } = $props();

  let p = $state(null);
  let plan = $state(null);     // the form
  let msg = $state({ at: '', text: '', ok: true });
  // What decides when the printer heats or gets power is control: locked like the buttons on the status page.
  const locked = $derived(session.known && session.control === false);

  async function load() {
    const r = await api('/api/drying', undefined, { timeout: 4000 });
    if (!r.ok) return;
    p = r.data.printers.find((x) => x.printer === printer) ?? null;
    if (p?.plan) plan ??= { ...p.plan, from: toClock(p.plan.from), to: toClock(p.plan.to) };
  }
  async function save(at, body) {
    const r = await api('/api/drying/settings', { printer, ...body });
    msg = { at, text: r.ok ? t('saved') : t(r.data.error || 'failed'), ok: r.ok };
    await load();
  }
  function savePlan(e) {
    e.preventDefault();
    const body = { ...plan, from: fromClock(plan.from), to: fromClock(plan.to), margin: +plan.margin };
    const problem = planProblem(body);
    if (problem) msg = { at: 'plan', text: t(problem), ok: false };
    else save('plan', { plan: body });
  }
  const goalText = (u, g) => (g === 0 ? t('auto_goal_material', { g: u.suggested ? `${u.suggested} %` : '–' }) : g < 0 ? t('auto_goal_never') : `${g} %`);
  // 1 January 2024 was a Monday.
  const dayName = (i, weekday) => new Date(2024, 0, 1 + i).toLocaleDateString(ui.lang, { weekday });

  onMount(() => poll(load, 10000));
</script>

{#snippet message(at)}
  {#if msg.at === at && msg.text}<span class={['msg', msg.ok ? 'ok' : 'err']} role="status">{msg.text}</span>{/if}
{/snippet}

{#if p && (p.units.length || p.on)}
  <div class="group">
    <div class="group-head">
      <h3>{t('set_autodry')}</h3>
      <p class="hint">{t('auto_desc')}</p>
    </div>
    <div class="fields">
      {#if locked}<p class="hint wide">{t('ctl_locked')} <a href="#settings/general/web">{t('ctl_unlock')}</a></p>{/if}
      <div class="wide actions-row"><label class="check"><input type="checkbox" disabled={locked} checked={p.on} onchange={(e) => save('on', { on: e.target.checked })}> {t('auto_on')}</label>{@render message('on')}</div>
      {#each p.units as u (u.id)}
        <div>
          <label for="goal_{u.id}">{t('auto_goal', { u: u.name })}</label>
          <select id="goal_{u.id}" disabled={locked} value={u.chosen} onchange={(e) => save('on', { unit: u.id, goal: +e.target.value })}>
            {#each GOALS as g (g)}<option value={g}>{goalText(u, g)}</option>{/each}
          </select>
        </div>
      {/each}
      <p class="hint wide">{t('auto_hint')}</p>
      <p class="hint wide">{t('auto_safety')}</p>
    </div>
  </div>
  {#if p.on && plan}
    <form class="group" onsubmit={savePlan} oninput={() => { if (msg.at === 'plan') msg = { at: '', text: '', ok: true }; }}>
      <div class="group-head">
        <h3>{t('plan_title')}</h3>
        <p class="hint">{t('plan_desc')}</p>
      </div>
      <div class="fields">
        <label class="wide check"><input type="checkbox" bind:checked={plan.on}> {t('plan_on')}</label>
        {#if plan.on}
          <div><label for="plan_from">{t('plan_from')}</label><input id="plan_from" type="time" required bind:value={plan.from}></div>
          <div><label for="plan_to">{t('plan_to')}</label><input id="plan_to" type="time" required bind:value={plan.to}></div>
          <div class="wide">
            <label for="plan_mode">{t('plan_mode')}</label>
            <select id="plan_mode" bind:value={plan.ask}>
              <option value={false}>{t('plan_mode_auto')}</option>
              <option value={true}>{t('plan_mode_ask')}</option>
            </select>
          </div>
          {#if plan.ask}
            <p class="hint wide">{t('plan_ask_hint')}</p>
          {:else}
            <fieldset class="wide">
              <legend>{t('plan_days')}</legend>
              {#each [0, 1, 2, 3, 4, 5, 6] as i (i)}
                <label class="check" title={dayName(i, 'long')}><input type="checkbox" aria-label={dayName(i, 'long')} checked={(plan.days >> i & 1) === 1} onchange={() => (plan.days ^= 1 << i)}> {dayName(i, 'short')}</label>
              {/each}
            </fieldset>
            <div>
              <label for="plan_margin">{t('plan_margin')}</label>
              <select id="plan_margin" bind:value={plan.margin}>{#each MARGINS as m (m)}<option value={m}>{t('plan_margin_n', { n: m })}</option>{/each}</select>
            </div>
            <p class="hint wide">{t('plan_margin_hint')}</p>
            <div class="wide callout warn">{t('plan_safety')}</div>
          {/if}
          <p class="hint wide">{t(p.plug ? 'plan_power' : 'plan_no_plug')}</p>
        {/if}
        <div class="wide actions-row"><button type="submit" disabled={locked}>{t('plan_save')}</button>{@render message('plan')}</div>
      </div>
    </form>
  {/if}
{/if}

<style>
  fieldset { display: flex; flex-wrap: wrap; gap: 6px 16px; border: 0; padding: 0; margin: 0; }
  legend { color: var(--dim); font-size: 13px; padding: 0; margin-bottom: 6px; }
  .actions-row .msg { margin: 0; }
</style>
