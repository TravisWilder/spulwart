<script>
  // Spool types: name, empty weight and picture, to choose from in the spool dialog.
  import { onMount } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t } from '../lib/i18n.svelte.js';
  import { couldBeEmpty } from '../lib/spools.js';
  import { MAX_TYPES, withType, withoutType } from '../lib/spooltypes.js';
  import { loadTypes, saveTypes, spoolTypes } from '../lib/spooltypes.svelte.js';
  import EmptySpoolsLink from './EmptySpoolsLink.svelte';
  import PhotoPicker from './PhotoPicker.svelte';
  import SpoolPhoto from './SpoolPhoto.svelte';

  let name = $state('');
  let g = $state('');
  let img = $state('');
  let filled = {};   // name and weight from the picture chosen last: another picture replaces them
  let onScale = $state(null);
  let msg = $state({ ok: true, text: '' });

  async function change(fn, done) {
    const r = await saveTypes(fn);
    msg = r.ok ? { ok: true, text: done } : { ok: false, text: t(r.data.error || 'failed') };
    return r.ok;
  }
  async function add(e) {
    e.preventDefault();
    const entry = { name: name.trim(), g, img };
    if (withType([], entry).length === 0) { msg = { ok: false, text: t('type_bad') }; return; }
    const known = spoolTypes.list.some((x) => x.name.toLowerCase() === entry.name.toLowerCase());
    if (!known && spoolTypes.list.length >= MAX_TYPES) { msg = { ok: false, text: t('type_full', { n: MAX_TYPES }) }; return; }
    if (await change((list) => withType(list, entry), t('type_saved', { name: entry.name }))) { name = g = img = ''; filled = {}; }
  }
  function edit(x) { name = x.name; g = String(x.g); img = x.img ?? ''; filled = {}; msg = { ok: true, text: '' }; }
  // The picture also fills in name and weight, but never replaces what was entered.
  function pick(p) {
    img = p?.id ?? '';
    if (!p) return;
    if (name.trim() === '' || name === filled.name) name = p.name;
    if (String(g).trim() === '' || g === filled.g) g = String(p.g);
    filled = { name: p.name, g: String(p.g) };
  }

  onMount(() => {
    loadTypes();
    return poll(async () => {
      const r = await api('/api/scale', undefined, { timeout: 4000 });
      onScale = r.ok && r.data.calibrated && r.data.stable && couldBeEmpty(r.data.grams, 1000) ? r.data.grams : null;
    }, 1000);
  });
</script>

<section>
  <div class="group first">
    <div class="group-head">
      <h3>{t('types_title')}</h3>
      <p class="hint">{t('types_hint')}</p>
      <EmptySpoolsLink />
    </div>
    <div class="fields"><div class="wide">
      {#if spoolTypes.list.length}
        <ul>
          {#each spoolTypes.list as x (x.name)}
            <li>{#if x.img}<SpoolPhoto id={x.img} name={x.name} />{/if}<span class="name">{x.name}</span><span class="g">{x.g} g</span>
              <button type="button" class="small sec" aria-label={`${t('edit')}: ${x.name}`} onclick={() => edit(x)}>{t('edit')}</button>
              <button type="button" class="small sec" aria-label={`${t('remove')}: ${x.name}`} onclick={() => change((list) => withoutType(list, x.name), '')}>×</button></li>
          {/each}
        </ul>
      {:else if spoolTypes.loaded}
        <p class="hint">{t('types_none')}</p>
      {/if}
      <form class="new" onsubmit={add}>
        <div class="n"><label for="type_name">{t('type_name')}</label><input id="type_name" maxlength="40" placeholder={t('type_example')} bind:value={name}></div>
        <div class="w"><label for="type_g">{t('empty_weight')}</label><span class="suffix" data-unit="g"><input id="type_g" inputmode="decimal" bind:value={g}></span></div>
        <div class="p"><PhotoPicker id={img} {name} onpick={pick} /></div>
        <button type="submit">{t('save')}</button>
      </form>
      {#if onScale !== null && String(onScale) !== g}
        <button type="button" class="small sec" onclick={() => (g = String(onScale))}>{t('empty_from_scale', { g: onScale })}</button>
      {/if}
      {#if msg.text}<div class={['msg', msg.ok ? 'ok' : 'err']} role="status">{msg.text}</div>{/if}
    </div></div>
  </div>
</section>

<style>
  ul { list-style: none; margin: 0 0 12px; padding: 0; display: grid; gap: 6px; }
  li { display: flex; gap: 8px; align-items: center; }
  .name { flex: 1; min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .g { font-variant-numeric: tabular-nums; }
  .new { display: flex; flex-wrap: wrap; gap: 0 12px; align-items: end; margin-bottom: 8px; }
  .n { flex: 3; min-width: 180px; }
  .w { flex: 1; min-width: 100px; }
  .p { flex: 1 1 100%; min-width: 0; margin-top: 10px; }
</style>
