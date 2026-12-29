<script>
  // Choose the picture of a spool type from the public list. The list is loaded only when it is opened.
  import { onMount } from 'svelte';
  import { t, ui } from '../lib/i18n.svelte.js';
  import { photoUrl, validPhotos } from '../lib/photos.js';
  import { loadPhotoList, loadRepo, photoList, repo } from '../lib/photos.svelte.js';
  import PhotoTiles from './PhotoTiles.svelte';
  import SpoolPhoto from './SpoolPhoto.svelte';

  let { id = '', name = '', onpick } = $props();   // onpick(entry of the list, or null = no picture)
  let open = $state(false);
  const list = $derived(validPhotos(photoList.data, ui.lang).map((x) => ({ ...x, key: x.id, img: x.id })));
  function toggle() { open = !open; if (open) loadPhotoList(); }
  function pick(p) { open = false; onpick(p); }
  onMount(loadRepo);
</script>

{#if photoUrl(repo.source, 'x')}
  <div class="now">
    {#if id}<SpoolPhoto {id} {name} size={64} />{/if}
    <button type="button" class="small sec" aria-expanded={open} onclick={toggle}>{t(id ? 'photo_other' : 'photo_choose')}</button>
    {#if id}<button type="button" class="small sec" onclick={() => pick(null)}>{t('photo_remove')}</button>{/if}
  </div>
  {#if open}
    {#if photoList.phase === 'failed'}
      <div class="msg err" role="status">{t('photo_failed')}</div>
    {:else if photoList.phase === 'ready'}
      <div class="tiles"><PhotoTiles items={list} selected={id} label={t('photo_choose')} onpick={pick} /></div>
    {:else}<div class="hint">{t('photo_loading')}</div>{/if}
  {/if}
{/if}

<style>
  .now { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; margin-bottom: 10px; }
  .tiles { margin-bottom: 12px; }
</style>
