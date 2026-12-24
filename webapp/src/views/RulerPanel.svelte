<script>
  // Opened spool, empty weight unknown: estimate it from three diameters (lib/ruler.js).
  import { t } from '../lib/i18n.svelte.js';
  import { estimate, lighterOne } from '../lib/ruler.js';

  let { spools, id, brand, label, gross, onuse } = $props();

  let rim = $state('');
  let winding = $state('');
  let core = $state('');
  const r = $derived(estimate({ rim, winding, core, gross, label }));
  const lighter = $derived(lighterOne(spools, { id, brand, label, gross }));
  const noSubmit = (e) => { if (e.key === 'Enter') e.preventDefault(); };   // it is part of the form of the spool
</script>

<div class="ruler">
  <svg viewBox="0 0 120 132" fill="none" stroke="currentColor" role="img" aria-label={t('ruler_picture')}>
    <circle cx="60" cy="56" r="52" stroke-width="1.5" />
    <circle cx="60" cy="56" r="36" fill="var(--acc)" fill-opacity=".35" stroke="none" />
    <circle cx="60" cy="56" r="18" fill="var(--card)" stroke-width="1.5" />
    <g stroke-width="1.2" stroke-linecap="round">
      <path d="M42 56h36M42 53v6M78 53v6" /><path d="M24 114h72M24 111v6M96 111v6" /><path d="M8 126h104M8 123v6M112 123v6" />
      <path d="M24 56v56M96 56v56M8 56v68M112 56v68" stroke-dasharray="1.5 3" stroke-width=".7" />
    </g>
    <g fill="currentColor" stroke="none" font-size="10" font-weight="600" text-anchor="middle"><text x="60" y="50">3</text><text x="16" y="117">2</text><text x="4" y="130">1</text></g>
  </svg>
  <div class="in">
    {#each [['rim', () => rim, (v) => (rim = v)], ['winding', () => winding, (v) => (winding = v)], ['core', () => core, (v) => (core = v)]] as [k, get, set], i (k)}
      <div><label for={`ruler_${k}`}>{i + 1} {t(`ruler_${k}`)}</label><span class="suffix" data-unit="mm"><input id={`ruler_${k}`} type="number" inputmode="decimal" min="0" max="500" step="any" value={get()} oninput={(e) => set(e.currentTarget.value)} onkeydown={noSubmit}></span></div>
    {/each}
  </div>
  <div class="out">
    <p class="hint">{t('ruler_hint')}</p>
    {#if lighter}<p class="hint">{t('ruler_lighter', { id: lighter.id, g: lighter.gross_g })}</p>{/if}
    <div role="status">
      {#if !r.error}
        <p>{t('ruler_result', { r: r.rest, e: r.empty })} <span class="hint">{t('ruler_off', { d: r.off })}</span></p>
      {:else if r.error !== 'missing'}
        <p class="msg err">{t('ruler_' + r.error)}</p>
      {/if}
    </div>
    {#if !r.error}<button type="button" class="small" onclick={() => onuse(r.empty)}>{t('ruler_use', { g: r.empty })}</button>{/if}
  </div>
</div>

<style>
  .ruler { display: flex; flex-wrap: wrap; gap: 10px 18px; align-items: flex-start; margin-top: 10px; }
  svg { width: 120px; height: 132px; flex: none; color: var(--dim); }
  .in { flex: 1 1 150px; display: grid; gap: 8px; }
  .out { flex: 2 1 240px; }
  .out p { margin: 0 0 8px; }
</style>
