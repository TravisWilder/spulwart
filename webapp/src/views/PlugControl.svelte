<script>
  // A smart plug in the printer tile: state, switch on and off, switch off after the print. ht: the plug
  // of an AMS HT (entry of printer.ht_plugs, name: its name), otherwise the printer's. The device decides
  // whether switching off is allowed.
  import { api } from '../lib/api.svelte.js';
  import { t, fmt } from '../lib/i18n.svelte.js';
  import { afterNote, offQuestions, plugActions } from '../lib/plug.js';

  let { printer, ht = null, name = '', reload } = $props();

  let busy = $state(false);
  let error = $state('');

  const plug = $derived(ht ?? printer.plug);
  const actions = $derived(plugActions(plug));
  const text = $derived.by(() => {
    if (plug.busy) return t('plug_busy');
    if (!plug.known) return plug.error ? t(plug.error) : t('plug_asking');
    if (!plug.on) return t('plug_off');
    return plug.watts === undefined ? t('plug_on') : `${t('plug_on')} · ${fmt(plug.watts, plug.watts < 10 ? 1 : 0)} W`;
  });
  const note = $derived.by(() => {
    if (!plug.known) return '';
    if (plug.fault) return t('plug_fault');
    if (plug.error) return t(plug.error);
    if (afterNote(plug)) return t(afterNote(plug));
    if (plug.on && plug.block === 'hot') return t('plug_block_hot', { c: printer.nozzle_c ?? '?' });
    return plug.on && ['drying', 'updating', 'unknown'].includes(plug.block) ? t(`plug_block_${plug.block}`) : '';
  });

  async function send(action) {
    const ask = ht ? t('plug_ask_ht', { u: name }) : offQuestions(printer).map((k) => t(k)).join('\n\n');
    if (action === 'off' && !confirm(ask)) return;
    const id = printer.id ?? 0;
    busy = true;
    error = '';
    const r = ['on', 'off'].includes(action)
      ? await api('/api/plug/switch', { printer: id, ...(ht ? { unit: ht.unit } : {}), on: action === 'on', ...(action === 'off' ? { confirm: true } : {}) })
      : await api('/api/plug/after', { printer: id, on: action !== 'keep' });
    busy = false;
    if (!r.ok) error = t(r.data.error || 'failed', { c: printer.nozzle_c ?? '?' });
    reload?.();
  }
</script>

<div class="plug">
  <span class={['lamp', plug.known && plug.on && 'on', (!plug.known && plug.error || plug.fault) && 'bad']}></span>
  <span class="what">{t('plug_socket')}{name ? ` ${name}` : ''}: {text}</span>
  {#if plug.control}
    {#each actions as a (a)}
      <button type="button" class={['small', a === 'off' ? 'danger' : a !== 'on' && 'sec']} disabled={busy} onclick={() => send(a)}>{t(`plug_do_${a}${ht ? '_ht' : ''}`, { u: name })}</button>
    {/each}
  {:else if actions.length}
    <span class="hint">{t('ctl_locked')} <a href="#settings/general">{t('ctl_unlock')}</a></span>
  {/if}
  <span role="status" class="note">
    {#if error}<span class="msg err">{error}</span>{:else if note}<span class="hint">{note}</span>{/if}
  </span>
</div>

<style>
  .plug { display: flex; gap: 8px; align-items: center; flex-wrap: wrap; margin: 4px 0 12px; }
  .lamp { flex: none; width: 9px; height: 9px; border-radius: 50%; border: 1px solid var(--dim); }
  .lamp.on { background: var(--ok); border-color: #0006; }
  .lamp.bad { background: var(--bad); border-color: #0006; }
  .what { font-variant-numeric: tabular-nums; }
  .note .msg { margin: 0; }
</style>
