<script>
  import { onMount } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';

  let dir = $state('/');
  let entries = $state([]);
  let error = $state('');

  async function open(path) {
    const r = await api('/api/sd/list?dir=' + encodeURIComponent(path));
    if (!r.ok) { error = t(r.data.error || 'failed'); return; }
    error = '';
    dir = r.data.dir;
    // Hide housekeeping folders of other systems (.fseventsd, .Spotlight-V100, ._*)
    entries = r.data.entries.filter((e) => !e.name.startsWith('.')).sort((a, b) => (b.dir - a.dir) || a.name.localeCompare(b.name));
  }
  const join = (name) => (dir === '/' ? '/' : dir + '/') + name;
  const parent = () => dir.slice(0, dir.lastIndexOf('/')) || '/';
  const size = (b) => (b === undefined ? '' : b < 1024 ? `${b} B` : `${(b / 1024).toFixed(1)} KB`);

  onMount(() => open('/'));
</script>

<section>
  <h2>{t('sd_files')}</h2>
  <div class="hint">{t('sd_files_hint')}</div>
  {#if error}
    <div class="msg err">{error}</div>
  {:else}
    <p><code>{dir}</code></p>
    <table>
      <tbody>
        {#if dir !== '/'}
          <tr><td><button class="small sec" onclick={() => open(parent())}>.. ({t('up')})</button></td><td></td></tr>
        {/if}
        {#each entries as e (e.name)}
          <tr>
            <td>
              {#if e.dir}
                <button class="small sec" onclick={() => open(join(e.name))}>{e.name}/</button>
              {:else}
                <a href={'/api/sd/file?path=' + encodeURIComponent(join(e.name))} download={e.name}>{e.name}</a>
              {/if}
            </td>
            <td class="num hint">{size(e.size)}</td>
          </tr>
        {/each}
      </tbody>
    </table>
  {/if}
</section>
