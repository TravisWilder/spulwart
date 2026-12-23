<script>
  // Color from a list: basic colors and the colors of the user's own spools.
  import { t, ui } from '../lib/i18n.svelte.js';
  import { ownColors, paletteColors } from '../lib/colors.js';
  import Swatches from './Swatches.svelte';
  let { spools, brand, material, exceptId, onpick } = $props();

  const SOME = 12;
  let open = $state(false);
  let all = $state(false);
  const own = $derived(open ? ownColors(spools, { brand, material, exceptId }) : []);
</script>

<details bind:open>
  <summary>{t('color_list')}</summary>
  {#if open}
    <div class="head">{t('colors_base')}</div>
    <div class="grid">
      {#each paletteColors(ui.lang) as c (c.name)}
        <button type="button" class="small sec pick" onclick={() => onpick(c)}><Swatches spool={c} /><span>{c.name}</span></button>
      {/each}
    </div>
    {#if own.length}
      <div class="head">{t('colors_own')}</div>
      <div class="grid">
        {#each all ? own : own.slice(0, SOME) as c, i (i)}
          <button type="button" class="small sec pick" title={c.brand} onclick={() => onpick(c)}><Swatches spool={c} /><span>{c.name || c.colors[0]}</span></button>
        {/each}
      </div>
      {#if own.length > SOME && !all}<button type="button" class="small sec more" onclick={() => (all = true)}>{t('show_all_n', { n: own.length })}</button>{/if}
    {/if}
  {/if}
</details>

<style>
  details { margin-top: 10px; }
  summary { cursor: pointer; width: fit-content; color: var(--dim); font-size: 13px; }
  summary:hover { color: var(--fg); }
  .head { color: var(--dim); font-size: 13px; margin: 10px 0 4px; }
  .grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(118px, 1fr)); gap: 6px; }
  .pick { display: flex; align-items: center; gap: 8px; min-width: 0; text-align: left; }
  .pick span:last-child { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .more { margin-top: 6px; }
</style>
