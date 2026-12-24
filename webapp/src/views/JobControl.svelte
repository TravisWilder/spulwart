<script>
  // Pause, resume or cancel the running print. The device signs the command; whether the
  // printer accepts it is shown afterwards in /api/status (cmd_seq, last_cmd_result).
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { withPrinter } from '../lib/printers.js';
  import { actionsFor, replyState } from '../lib/jobctl.js';

  let { printer, reload } = $props();

  let busy = $state(false);
  let error = $state('');
  let waiting = $state(null);   // { base, until }: the printer's reply is pending
  let now = $state(Date.now());

  const actions = $derived(printer.link === 'online' ? actionsFor(printer.job_state) : []);
  const reply = $derived(waiting ? replyState(waiting, printer, now) : '');

  // Check the deadline on every new status poll.
  $effect(() => { void printer; now = Date.now(); });

  async function send(action) {
    if (action !== 'resume' && !confirm(t(`ctl_confirm_${action}`))) return;
    busy = true;
    error = '';
    waiting = null;
    const base = printer.cmd_seq ?? 0;
    const r = await api(withPrinter('/api/printer/control', printer.id ?? 0), { action });
    busy = false;
    if (!r.ok) {
      const own = { offline: 'slicer_offline', no_signing: 'ctl_no_signing' };
      error = t(own[r.data.error] ?? r.data.error ?? 'failed');
      return;
    }
    waiting = { base, until: Date.now() + 15000 };
    reload?.();
  }
</script>

{#if actions.length}
  <div class="ctl">
    {#if printer.control === 'ok'}
      {#each actions as a (a)}
        <button type="button" class={['small', a === 'stop' ? 'danger' : a === 'pause' ? 'sec' : '']} disabled={busy || reply === 'waiting'} onclick={() => send(a)}>{t(`ctl_${a}`)}</button>
      {/each}
    {:else if printer.control === 'locked'}
      <span class="hint">{t('ctl_locked')} <a href="#settings/general/web">{t('ctl_unlock')}</a></span>
    {:else}
      <span class="hint">{t('ctl_no_signing')} <a href="#settings/printer/all">{t('ctl_setup')}</a></span>
    {/if}
    <span role="status">
      {#if error}<span class="msg err">{error}</span>
      {:else if reply === 'waiting'}<span class="hint">{t('ctl_sending')}</span>
      {:else if reply === 'ok'}<span class="msg ok">{t('ctl_accepted')}</span>
      {:else if reply === 'none'}<span class="msg err">{t('slicer_noreply')}</span>
      {:else if reply === 'failed'}<span class="msg err">{t('ctl_rejected', { m: printer.last_cmd_result })}</span>{/if}
    </span>
  </div>
{/if}

<style>
  .ctl { display: flex; gap: 8px; align-items: center; flex-wrap: wrap; margin-top: 8px; }
  .ctl .msg { margin: 0; }
</style>
