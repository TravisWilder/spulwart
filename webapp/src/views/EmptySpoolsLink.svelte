<script>
  // Link to the public list of empty weights with pictures (docs/<language>/empty-spools.md); nothing if this
  // firmware has no public repository.
  import { onMount } from 'svelte';
  import { t, ui } from '../lib/i18n.svelte.js';
  import { loadRepo, repo } from '../lib/photos.svelte.js';
  import { emptySpoolsUrl } from '../lib/project.js';

  let { full = false } = $props();   // full: whole row of a form
  const url = $derived(emptySpoolsUrl(repo.source, ui.lang));
  onMount(loadRepo);
</script>

{#if url}<div class={['hint', full && 'full']}><a href={url} target="_blank" rel="noopener noreferrer">{t('empty_list')}</a></div>{/if}
