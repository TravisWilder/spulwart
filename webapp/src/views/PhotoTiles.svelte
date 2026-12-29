<script>
  // Pictures of empty spools to tap on, each with name and empty weight.
  import { photoUrl } from '../lib/photos.js';
  import { repo } from '../lib/photos.svelte.js';

  let { items, selected = '', label, onpick } = $props();   // items: [{ key, img, name, g }], selected: a key, onpick(item)
</script>

<div class="pics" role="group" aria-label={label}>
  {#each items as x (x.key)}
    <button type="button" class="sec" aria-pressed={x.key === selected} onclick={() => onpick(x)}>
      <img src={photoUrl(repo.source, x.img)} alt="" loading="lazy" referrerpolicy="no-referrer" onerror={(e) => (e.currentTarget.style.visibility = 'hidden')}>
      <span>{x.name}</span><span class="g">{x.g} g</span></button>
  {/each}
</div>

<style>
  .pics { display: grid; grid-template-columns: repeat(auto-fill, minmax(118px, 1fr)); gap: 8px; }
  button { display: flex; flex-direction: column; gap: 2px; padding: 6px; font-size: 13px; text-align: left; min-width: 0; overflow-wrap: anywhere; }
  button[aria-pressed='true'] { border-color: var(--acc); }
  img { width: 100%; aspect-ratio: 1; object-fit: cover; border-radius: 5px; margin-bottom: 4px; }
  .g { color: var(--dim); font-variant-numeric: tabular-nums; }
</style>
