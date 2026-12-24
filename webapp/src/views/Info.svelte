<script>
  // About Spulwart: version, links to the public repository, licenses.
  import { onMount } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t, ui } from '../lib/i18n.svelte.js';
  import { projectLinks } from '../lib/project.js';

  let st = $state(null);
  const links = $derived(projectLinks(st?.default_url, ui.lang));

  onMount(async () => {
    const r = await api('/api/update');
    if (r.ok) st = r.data;
  });
</script>

<section>
  <h2>{t('set_info')}</h2>
  <div class="group first">
    <div class="group-head">
      <h3>Spulwart</h3>
      <p class="hint">{t('info_text')}</p>
    </div>
    <div class="fields">
      {#if st?.current}<div class="wide hint">{t('version')}: <b class="ver">{st.current}</b></div>{/if}
    </div>
  </div>
  {#if links.length}
    <div class="group">
      <div class="group-head">
        <h3>{t('info_project')}</h3>
        <p class="hint">{t('info_project_hint')}</p>
      </div>
      <div class="fields">
        <ul class="wide">
          {#each links as [key, url] (key)}<li><a href={url} target="_blank" rel="noopener noreferrer">{t(key)}</a></li>{/each}
        </ul>
      </div>
    </div>
  {/if}
  <div class="group">
    <div class="group-head">
      <h3>{t('lic_title')}</h3>
      <p class="hint">{t('lic_text')}</p>
    </div>
    <div class="fields">
      <div class="wide"><a href="/licenses" target="_blank" rel="noopener">{t('lic_link')}</a></div>
    </div>
  </div>
</section>

<style>
  .ver { color: var(--fg); font-weight: 600; }
  ul { list-style: none; margin: 0; padding: 0; display: grid; gap: 10px; }
</style>
