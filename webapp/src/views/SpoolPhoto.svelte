<script>
  // Small picture of an empty spool, a click opens it large. Nothing without internet or if it no longer exists.
  import { onMount } from 'svelte';
  import { t } from '../lib/i18n.svelte.js';
  import { photoUrl } from '../lib/photos.js';
  import { loadRepo, repo } from '../lib/photos.svelte.js';

  let { id, name, size = 48 } = $props();
  const url = $derived(photoUrl(repo.source, id));
  let failed = $state('');
  onMount(loadRepo);
</script>

{#if url && failed !== url}
  <a href={url} target="_blank" rel="noopener noreferrer" title={t('photo_open')}><img src={url} alt={t('photo_of', { name })} width={size} height={size} loading="lazy" referrerpolicy="no-referrer" onerror={() => (failed = url)}></a>
{/if}

<style>
  a { flex: none; line-height: 0; }
  img { border-radius: 6px; border: 1px solid var(--line); object-fit: cover; }
</style>
