<script>
  // Automatic drying in the printer tile: which AMS are too damp, approve, what is running, stop.
  import { api } from '../lib/api.svelte.js';
  import { autoState, planWindow } from '../lib/autodry.js';
  import { t, ui } from '../lib/i18n.svelte.js';

  let { printer, unitName, reload } = $props();

  let busy = $state(false);
  let error = $state('');

  const a = $derived(autoState(printer));
  const damp = (u) => `${unitName(u.id)} (${t('auto_damp', { h: u.humidity_pct ?? '?', g: u.auto.goal })})`;
  const names = (list) => list.map((u) => unitName(u.id)).join(', ');
  const clock = (s) => new Date(s * 1000).toLocaleTimeString(ui.lang, { hour: '2-digit', minute: '2-digit' });
  const plan = $derived.by(() => {
    const auto = printer.dry_auto, w = planWindow(auto, Date.now());
    if (!w) return '';
    const day = w.day === 'later' ? new Date(w.from).toLocaleDateString(ui.lang, { weekday: 'long' }) : t(`plan_${w.day}`);
    const when = w.open ? t('plan_open', { t: clock(w.to / 1000) }) : t('plan_next', { d: day, f: clock(w.from / 1000), t: clock(w.to / 1000) });
    return `${when} ${auto.powered ? t('plan_powered') : w.open ? '' : t(`plan_does_${auto.plan}`, { m: auto.margin })}`;
  });
  const notes = $derived(a && !a.quiet ? a.due.filter((u) => u.auto.note) : []);

  async function send(body) {
    busy = true;
    error = '';
    const r = await api('/api/drying/run', { printer: printer.id ?? 0, ...body });
    busy = false;
    if (!r.ok) error = t(r.data.error === 'no_signing' ? 'ctl_no_signing' : r.data.error || 'failed');
    reload?.();
  }
</script>

{#snippet waiting()}
  {#each a.pending as u (u.id)}<p class="hint">{damp(u)}: {t('auto_pending', { t: clock(u.auto.due_at) })}</p>{/each}
{/snippet}

{#snippet schedule()}
  {#if plan}<p class="hint"><b>{t('plan_title')}:</b> {plan}</p>{/if}
{/snippet}

{#if a?.quiet}
  <div class="auto quiet" role="status">
    {#if a.pending.length || a.damp.length}
      <p class="hint"><b>{t('auto_title')}:</b> {t('auto_watching')}{a.damp.length ? ` ${t('auto_due')} ${a.damp.map(damp).join(', ')}.` : ''}</p>{@render waiting()}
    {:else}<p class="hint"><b>{t('auto_title')}:</b> {t(printer.link === 'online' ? 'auto_quiet' : 'auto_wait_offline')}</p>{/if}
    {@render schedule()}
  </div>
{:else if a}
  <div class={['callout', 'auto', (a.due.length || a.stuck.length) && 'warn']} role="status">
    {#if a.heating.length}<p><b>{t('auto_title')}:</b> {t(a.heating.length > 1 ? 'auto_heating_many' : 'auto_heating', { u: names(a.heating) })}{a.queued.length ? ` ${t('auto_next', { u: names(a.queued) })}` : ''}</p>
    {:else if a.queued.length}<p><b>{t('auto_title')}:</b> {t('auto_queued', { u: names(a.queued) })} {t(`auto_wait_${a.wait}`)}</p>{/if}
    {#if a.cooling.length}<p>{t('auto_cooling', { u: names(a.cooling) })}</p>{/if}
    {#if a.due.length}
      <p><b>{t('auto_due')}</b> {a.due.map(damp).join(', ')}</p>
      {#each notes as u (u.id)}<p class="hint">{unitName(u.id)}: {t(`auto_note_${u.auto.note}`)}</p>{/each}
      <p class="hint">{t('auto_due_hint')}</p>
    {/if}
    {@render waiting()}
    {@render schedule()}
    {#each a.stuck as u (u.id)}
      <p><b>{unitName(u.id)}:</b> {t('auto_stuck', { h: u.humidity_pct ?? '?', g: u.auto.goal })}
        {#if printer.control === 'ok'}<button type="button" class="small sec" disabled={busy} onclick={() => send({ unit: u.id, retry: true })}>{t('auto_retry')}</button>{/if}</p>
    {/each}
    {#if a.due.length || a.active}
      <div class="do">
        {#if printer.control === 'ok'}
          {#if a.due.length}<button type="button" class="small" disabled={busy} onclick={() => send({ go: true })}>{t('auto_go')}</button>{/if}
          {#if a.active}<button type="button" class="small danger" disabled={busy} onclick={() => send({ go: false })}>{t('auto_stop')}</button>{/if}
        {:else if printer.control === 'locked'}<span class="hint">{t('ctl_locked')} <a href="#settings/general/web">{t('ctl_unlock')}</a></span>
        {:else}<span class="hint">{t('ctl_no_signing')} <a href="#settings/printer/all">{t('ctl_setup')}</a></span>{/if}
      </div>
    {/if}
    {#if error}<p class="msg err">{error}</p>{/if}
  </div>
{/if}

<style>
  .auto { margin-top: 12px; }
  .auto p { margin: 0 0 6px; }
  .quiet p { margin: 0 0 2px; }
  .auto p button { margin-left: 6px; }
  .do { display: flex; flex-wrap: wrap; gap: 8px; margin-top: 8px; }
</style>
