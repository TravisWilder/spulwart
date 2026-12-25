<script>
  // Slicer filament profile and K values of a spool. The choices are the user's own profiles
  // (Settings > Printer), those seen at the printer and the generic ones.
  import { onMount, untrack } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { fmt, t } from '../lib/i18n.svelte.js';
  import { printers, several } from '../lib/printers.svelte.js';
  import { withPrinter } from '../lib/printers.js';
  import { genericFor, genericName, kChoices, kToSpool } from '../lib/profiles.js';

  // f: form of the spool dialog (material, subtype, slicer_profile, profile_id)
  let { f, k = $bindable(), slot = null } = $props();

  let data = $state(null);
  let own = $state([]);
  let groups = $state([]);
  let reading = $state(false);

  const generic = $derived(data?.generic ?? []);
  const auto = $derived(genericFor(generic, f.material, f.subtype));
  // Without an own profile, what the slot currently reports counts, otherwise the generic one.
  const slotProfile = $derived(slot === null ? null : data?.seen.find((s) => s.slot === slot) ?? null);
  const effective = $derived(f.profile_id || slotProfile?.id || auto?.id || '');
  // Name in the slicer; '' = only the identifier is known.
  const known = (id) => own.find((p) => p.id === id)?.name ?? generic.filter((g) => g.id === id).map(genericName)[0] ?? '';
  const nameOf = (id) => known(id) || id;
  const seen = $derived.by(() => {
    const m = new Map();
    for (const s of data?.seen ?? []) {
      if (!own.some((p) => p.id === s.id) && !generic.some((g) => g.id === s.id) && !m.has(s.id)) m.set(s.id, s);
    }
    return [...m.values()];
  });
  const unknown = $derived(f.profile_id && ![...own, ...generic, ...seen].some((p) => p.id === f.profile_id));

  // The name goes with the profile; one typed in by hand stays if the new profile has none.
  function choose(id) {
    const before = known(f.profile_id), name = known(id);
    f.profile_id = id;
    if (name || f.slicer_profile === before) f.slicer_profile = name;
  }

  // Rebuild the K value choices when the profile or the table changes; the saved choice stays.
  $effect(() => {
    const id = effective, rows = data?.rows ?? [];
    untrack(() => { groups = data ? kChoices(rows, id, k) : []; });
  });
  function pick(g, v) {
    g.value = v;
    k = kToSpool(groups);
  }

  async function load() {
    // One table per printer, read one after the other and merged.
    const all = [];
    for (const id of ids()) {
      const r = await api(withPrinter('/api/cali', id), undefined, { timeout: 6000 });
      if (!r.ok) return false;
      all.push({ ...r.data, rows: r.data.rows.map((x) => ({ ...x, printer: id })) });
    }
    data = { ...all[0], rows: all.flatMap((d) => d.rows), seen: all.flatMap((d) => d.seen), age_s: Math.min(...all.map((d) => d.age_s)) };
    return true;
  }
  const ids = () => (printers.list.length ? printers.list.map((p) => p.id) : [0]);
  const nameOfPrinter = (id) => printers.list.find((p) => p.id === id)?.name || `P${id + 1}`;
  async function reread() {
    reading = true;
    for (const id of ids()) {
      const gen = data?.generation;
      const r = await api(withPrinter('/api/cali/refresh', id), {});   // not connected: skip
      for (let i = 0; r.ok && i < 8; i++) {
        await new Promise((d) => setTimeout(d, 700));
        if (await load() && data.generation !== gen) break;
      }
    }
    reading = false;
  }
  onMount(async () => {
    api('/api/store?name=profiles').then((r) => { if (r.ok) own = r.data.profiles ?? []; });
    if (await load() && data.signing && data.age_s < 0) reread();
  });
</script>

<div class="wide">
  <label for="profile_id">{t('slicer_profile')}</label>
  <select id="profile_id" value={f.profile_id} onchange={(e) => choose(e.currentTarget.value)}>
    <option value="">{auto ? t('profile_auto_as', { p: nameOf(auto.id) }) : t('profile_auto')}</option>
    {#if unknown}<option value={f.profile_id}>{f.slicer_profile || f.profile_id}</option>{/if}
    {#if own.length}<optgroup label={t('profile_own')}>{#each own as p (p.id)}<option value={p.id}>{p.name}</option>{/each}</optgroup>{/if}
    {#if seen.length}<optgroup label={t('profile_seen')}>{#each seen as p (p.id)}<option value={p.id}>{p.id} · {p.type} ({p.name})</option>{/each}</optgroup>{/if}
    <optgroup label={t('profile_generics')}>{#each generic as g (g.id)}<option value={g.id}>{genericName(g)}</option>{/each}</optgroup>
  </select>
  {#if slotProfile && slotProfile.id !== effective}
    <button type="button" class="small sec gap" onclick={() => choose(slotProfile.id)}>{t('profile_from_slot', { p: nameOf(slotProfile.id), s: slotProfile.name })}</button>
  {/if}
</div>
{#snippet again()}
  {#if data?.signing}
    <button type="button" class={['sec', 'icon', 'again', reading && 'busy']} disabled={reading} title={t('k_reread')} aria-label={t('k_reread')} onclick={reread}>
      <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M13.2 8a5.2 5.2 0 1 1-1.6-3.8M13.4 1.8v3h-3" /></svg>
    </button>
  {/if}
{/snippet}
{#if data?.signing || k.length}
  {#each groups as g, i (g.key)}
    <div class="wide">
      <span class="head"><label for={'k-' + g.key}>{several() ? `${nameOfPrinter(g.printer)} · ` : ''}{t('k_for', { side: t(g.extruder === 1 ? 'nozzle_left' : 'nozzle_right'), d: fmt(g.diameter, 1), flow: g.flow === 'H' ? ' High Flow' : '' })}</label>{#if i === 0}{@render again()}{/if}</span>
      <select id={'k-' + g.key} value={g.value} onchange={(e) => pick(g, e.currentTarget.value)}>
        <option value="">{t('k_default')}</option>
        {#each g.options as o (o.value)}<option value={o.value}>{fmt(o.k, 3)} · {o.name}{o.missing ? ` (${t('k_missing')})` : ''}</option>{/each}
      </select>
    </div>
  {/each}
  {#if reading || (data && !groups.length)}
    <div class={['hint', groups.length ? 'full' : 'wide none']}>{t(reading ? 'k_reading' : 'k_none')}{#if !groups.length}{@render again()}{/if}</div>
  {/if}
{/if}

<style>
  .wide { grid-column: span 2; }
  .head { display: flex; align-items: end; justify-content: space-between; gap: 6px; }
  .again { padding: 2px 4px; border-color: transparent; }
  .again svg { width: 14px; height: 14px; }
  .none { align-self: end; padding-bottom: 8px; display: flex; align-items: center; gap: 6px; }
  .gap { margin-top: 6px; }
</style>
