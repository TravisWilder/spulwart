<script>
  // The user's own filament profiles from Bambu Studio, stored on the device.
  import { onMount } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { mergeProfiles, readProfileFile } from '../lib/profiles.js';

  let list = $state([]);
  let msg = $state({ ok: true, text: '' });

  async function store(next, done) {
    const r = await api('/api/store?name=profiles', { profiles: next });
    if (r.ok) list = next;
    msg = r.ok ? { ok: true, text: done } : { ok: false, text: t(r.data.error || 'failed') };
  }
  async function add(e) {
    const files = [...e.currentTarget.files];
    e.currentTarget.value = '';
    let found = [], skipped = 0;
    for (const f of files) {
      try {
        const r = await readProfileFile(f.name, await f.arrayBuffer());
        found = mergeProfiles(found, r.found);
        skipped += r.skipped;
      } catch { skipped++; }
    }
    if (!found.length) { msg = { ok: false, text: t('profiles_nothing', { n: skipped }) }; return; }
    await store(mergeProfiles(list, found), t('profiles_added', { n: found.length }));
  }
  onMount(async () => {
    const r = await api('/api/store?name=profiles');
    if (r.ok) list = r.data.profiles ?? [];
  });
</script>

<section>
  <div class="group">
    <div class="group-head">
      <h3>{t('profiles_title')}</h3>
      <p class="hint">{t('profiles_desc')}</p>
    </div>
    <div class="fields"><div class="wide">
  <div class="hint">{t('profiles_hint')}</div>
  {#if list.length}
    <ul>
      {#each list as p (p.id)}
        <li><span>{p.name}</span> <span class="hint">{p.type}</span>
          <button type="button" class="small sec" aria-label={t('profiles_remove', { p: p.name })} onclick={() => store(list.filter((x) => x.id !== p.id), '')}>×</button></li>
      {/each}
    </ul>
  {/if}
  <input type="file" multiple accept=".json,.zip,.bbsflmt,.bbscfg" aria-label={t('profiles_add')} onchange={add}>
  {#if msg.text}<div class={['msg', msg.ok ? 'ok' : 'err']} role="status">{msg.text}</div>{/if}
    </div></div>
  </div>
</section>

<style>
  ul { list-style: none; margin: 8px 0; padding: 0; display: grid; gap: 4px; }
  li { display: flex; gap: 8px; align-items: center; }
  li button { margin-left: auto; }
</style>
