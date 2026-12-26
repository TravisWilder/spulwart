<script>
  // Update in progress in the header, even if another browser or a script started it.
  import { api } from '../lib/api.svelte.js';
  import { live } from '../lib/live.svelte.js';
  import { outdated, running } from '../lib/live.js';
  import { t } from '../lib/i18n.svelte.js';
  import { unsaved } from '../lib/unsaved.js';

  const u = $derived(live.st.update);
  const fresh = $derived(outdated(live.st) && !running(live.st));
  let hidden = $state(false);   // message about the result dismissed
  let ask = $state(false);      // there is unsaved input: do not reload automatically
  let seen = $state('');        // announced version dismissed
  let leaving = $state(false);  // safe mode: restart asked for

  async function leave() {
    leaving = true;
    const r = await api('/api/reboot', {});
    if (!r.ok) leaving = false;
  }
  $effect(() => { if (!live.st.safe) leaving = false; });

  $effect(() => { if (running(live.st)) hidden = false; });
  $effect(() => {
    void live.st;   // with every answer again: the input may have been saved since
    if (!fresh) return;
    ask = unsaved();
    if (ask) return;
    const timer = setTimeout(() => { if (unsaved()) ask = true; else location.reload(); }, 1500);
    return () => clearTimeout(timer);
  });

  const text = $derived.by(() => {
    if (fresh) return t(ask ? 'upd_bar_reload' : 'upd_bar_done', { v: live.st.version });
    if (running(live.st) && live.st.reach === 'lost') return t('upd_bar_lost');
    if (u?.phase === 'failed') return `${t('upd_bar_failed')} ${t(u.error || 'failed')}`;
    if (u?.phase === 'preparing' && !u.version) return t('upd_bar_start');
    return u ? t('upd_bar_' + u.phase, { v: u.version }) : '';
  });
</script>

{#if live.st.safe}
  <div class="bar warn">
    <span role="status"><b>{t('safe_title')}</b>{' '}{t('safe_text')}</span>
    <a class="small" href="#settings/log">{t('safe_log')}</a>
    <button class="small" onclick={leave} disabled={leaving}>{t('safe_leave')}</button>
  </div>
{/if}
{#if live.st.found && live.st.found !== seen && !text}
  <div class="bar">
    <span role="status">{t('upd_new_bar', { v: live.st.found })}</span>
    <a class="small" href="#settings/update">{t('upd_new_go')}</a>
    <button class="small sec" onclick={() => (seen = live.st.found)}>{t('close')}</button>
  </div>
{/if}
{#if text && (fresh || !hidden)}
  <div class={['bar', fresh && 'ok', (u?.phase === 'failed' || live.st.reach === 'lost') && 'bad', u?.phase === 'unchanged' && 'warn']}>
    <span role="status">{text}</span>
    {#if live.st.reach === 'lost'}
      <!-- no bar: the progress is unknown -->
    {:else if u?.phase === 'writing' && !fresh}
      <progress value={u.percent} max="100" aria-label={text}></progress><span class="pct">{u.percent} %</span>
    {:else if running(live.st)}
      <progress aria-label={text}></progress>
    {/if}
    {#if fresh && ask}<button class="small" onclick={() => location.reload()}>{t('reload')}</button>{/if}
    {#if u && !fresh && !running(live.st)}
      <button class="small sec" onclick={() => (hidden = true)}>{t('close')}</button>
    {/if}
  </div>
{/if}

<style>
  .bar { flex-basis: 100%; order: 9; display: flex; flex-wrap: wrap; align-items: center; gap: 6px 14px; font-size: 14px; padding: 8px 12px;
    border: 1px solid color-mix(in srgb, var(--acc) 40%, transparent); border-radius: 6px; background: color-mix(in srgb, var(--acc) 12%, transparent); }
  .bar.ok { border-color: color-mix(in srgb, var(--ok) 40%, transparent); background: color-mix(in srgb, var(--ok) 12%, transparent); }
  .bar.warn { border-color: color-mix(in srgb, var(--warn) 40%, transparent); background: color-mix(in srgb, var(--warn) 12%, transparent); }
  .bar.bad { border-color: color-mix(in srgb, var(--bad) 40%, transparent); background: color-mix(in srgb, var(--bad) 12%, transparent); }
  progress { flex: 1 1 160px; width: auto; height: 8px; accent-color: var(--acc); }
  .pct { font-variant-numeric: tabular-nums; min-width: 4ch; text-align: right; }
</style>
