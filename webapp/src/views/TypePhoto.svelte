<script>
  // Spool dialog: picture of the current spool type, and choosing the type by its picture. Nothing as long as
  // none of the types has a picture.
  import { onMount, tick } from 'svelte';
  import { t } from '../lib/i18n.svelte.js';
  import { photoUrl } from '../lib/photos.js';
  import { loadRepo, repo } from '../lib/photos.svelte.js';
  import PhotoTiles from './PhotoTiles.svelte';
  import SpoolPhoto from './SpoolPhoto.svelte';

  let { types, selected = '', onpick } = $props();   // types: the saved ones, selected: `t:<name>`, onpick(key)
  let open = $state(false);
  let button = $state();
  const items = $derived(types.filter((x) => photoUrl(repo.source, x.img)).map((x) => ({ ...x, key: `t:${x.name}` })));
  const now = $derived(items.find((x) => x.key === selected));
  async function pick(x) {
    open = false;
    onpick(x.key);
    await tick();
    button?.focus();   // the tile that had it is gone
  }
  onMount(loadRepo);
</script>

{#if items.length}
  <div class="full">
    <div class="now">
      {#if now}<SpoolPhoto id={now.img} name={now.name} size={72} />{/if}
      <button type="button" class="small sec" aria-expanded={open} bind:this={button} onclick={() => (open = !open)}>{t('type_by_photo')}</button>
    </div>
    {#if open}<PhotoTiles {items} {selected} label={t('type_by_photo')} onpick={pick} />{/if}
  </div>
{/if}

<style>
  .now { display: flex; flex-wrap: wrap; align-items: center; gap: 10px; }
  .now:not(:last-child) { margin-bottom: 8px; }
</style>
