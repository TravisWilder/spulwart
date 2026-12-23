<script>
  // Choose the time zone by region and city. Stored are the city (only for display)
  // and its POSIX rule; a custom rule is still possible.
  import { onMount } from 'svelte';
  import { ui, t } from '../lib/i18n.svelte.js';
  import { regions, regionOf, cityLabel, zonesIn, find, browserZone, resolve, timeThere } from '../lib/timezone.js';

  let { posix = $bindable(), name = $bindable() } = $props();

  const own = browserZone();
  let picked = $state(null);   // selected region while no city has been chosen for it yet
  let now = $state(new Date());

  const current = $derived(resolve(posix, name, own));
  const region = $derived(picked ?? (current ? regionOf(current) : 'custom'));
  const cities = $derived(region === 'custom' ? [] : zonesIn(region, ui.lang));
  const city = $derived(current && regionOf(current) === region ? current : '');
  const there = $derived(city ? timeThere(city, ui.lang, now) : '');

  function pickRegion(e) {
    picked = e.target.value;
    if (picked === 'custom') name = '';
    else {
      const only = zonesIn(picked, ui.lang);
      if (only.length === 1) pickCity(only[0].name);
    }
  }
  function pickCity(n) {
    const z = find(n);
    if (!z) return;
    name = z.name;
    posix = z.posix;
    picked = null;
  }

  onMount(() => {
    const timer = setInterval(() => (now = new Date()), 10000);
    return () => clearInterval(timer);
  });
</script>

<div>
  <label for="tz_region">{t('tz_region')}</label>
  <select id="tz_region" value={region} onchange={pickRegion}>
    {#each regions as r (r)}<option value={r}>{t('tz_' + r)}</option>{/each}
    <option value="custom">{t('tz_custom')}</option>
  </select>
</div>
{#if region === 'custom'}
  <div>
    <label for="tz_posix">{t('tz_posix')}</label>
    <input id="tz_posix" maxlength="63" autocomplete="off" spellcheck="false" required placeholder="CET-1CEST,M3.5.0,M10.5.0/3" bind:value={posix}>
  </div>
{:else}
  <div>
    <label for="tz_city">{t('tz_city')}</label>
    <select id="tz_city" value={city} required onchange={(e) => pickCity(e.target.value)}>
      {#if !city}<option value="" disabled>{t('tz_choose')}</option>{/if}
      {#each cities as c (c.name)}<option value={c.name}>{c.label}</option>{/each}
    </select>
  </div>
{/if}
{#if there}<p class="hint wide">{t('tz_there', { time: there })}</p>{/if}
{#if own && own.name !== city}
  <div class="wide"><button type="button" class="small sec" onclick={() => pickCity(own.name)}>{t('tz_browser', { zone: cityLabel(own.name, ui.lang) })}</button></div>
{/if}
