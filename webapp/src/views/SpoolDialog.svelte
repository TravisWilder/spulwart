<script>
  import { onMount, untrack } from 'svelte';
  import { api, poll } from '../lib/api.svelte.js';
  import { t, fmt, ui } from '../lib/i18n.svelte.js';
  import { nfc, recentTag } from '../lib/nfc.svelte.js';
  import EmptySpoolsLink from './EmptySpoolsLink.svelte';
  import ProfileField from './ProfileField.svelte';
  import Swatches from './Swatches.svelte';
  import { leavesOf, sameName, freePlaces, fits, firstFit, ranges } from '../lib/storage.js';
  import ColorList from './ColorList.svelte';
  import { allTags, couldBeEmpty, fullSpoolEmpty, maxEmpty, parsePrice, placeText, suggestEmpty, surelyFull, MAX_TAGS } from '../lib/spools.js';
  import { dayOf, dryState, dryText, unixOf } from '../lib/care.js';
  import { views } from '../lib/views.svelte.js';
  import { isPaletteName, parseHex } from '../lib/colors.js';
  import { typesFromSpools, withType } from '../lib/spooltypes.js';
  import { loadTypes, saveTypes, spoolTypes } from '../lib/spooltypes.svelte.js';
  import LabelDialog from './LabelDialog.svelte';
  import RulerPanel from './RulerPanel.svelte';
  import SpoolHistory from './SpoolHistory.svelte';
  import TypePhoto from './TypePhoto.svelte';
  import { removeSpool } from '../lib/remove.js';

  let { spool, spools = [], slot = null, slotName = '', onsaved, ondeleted, onclose } = $props();

  const COMMON = ['PLA', 'PLA+', 'PETG', 'ABS', 'ASA', 'TPU', 'PA', 'PC', 'PVA', 'HIPS', 'PLA-CF', 'PETG-CF', 'PA-CF', 'PET-CF'];
  const materials = $derived([...new Set([...spools.map((s) => s.material).sort(), ...COMMON])]);
  const brands = $derived([...new Set(spools.map((s) => s.brand).filter(Boolean))].sort());
  const textFields = ['material', 'subtype', 'brand', 'color_name', 'slicer_profile', 'profile_id', 'location', 'note', 'tag'];
  const numFields = ['nozzle_min_c', 'nozzle_max_c', 'label_g', 'empty_g', 'gross_g'];
  // The dialog works on a copy of the spool made when it was opened.
  const s0 = untrack(() => spool);
  const isNew = !s0.id;

  // Form values as text; empty number fields mean "unknown".
  const num = (v, unknownBelow) => (v === undefined || v === null || v < unknownBelow ? '' : String(v));
  let f = $state({
    ...Object.fromEntries(textFields.map((k) => [k, s0[k] ?? ''])),
    nozzle_min_c: num(s0.nozzle_min_c, 1), nozzle_max_c: num(s0.nozzle_max_c, 1),
    label_g: num(s0.label_g ?? 1000, 0), empty_g: num(s0.empty_g, 0), gross_g: num(s0.gross_g, 0),
    colors: s0.colors?.length ? [...s0.colors] : ['#808080'],
    alpha: (s0.colors?.length ? s0.colors : ['']).map((_, i) => s0.alpha?.[i] ?? 255),
    td: s0.td > 0 ? String(s0.td) : '',
    price: s0.price > 0 ? s0.price.toFixed(2).replace('.', ui.lang === 'de' ? ',' : '.') : '',
    tags: [...(s0.tags ?? [])],
    count: String(s0.count ?? 1),
    archived: !!s0.archived,
    empty_est: !!s0.empty_est,
    bambu_unlink: false,
    weighed: false,
    place: s0.place ? String(s0.place) : '',
    out: !!(s0.out && s0.location),
    dried: dayOf(s0.dried),
  });
  let k = $state((s0.k ?? []).map((x) => ({ ...x })));

  // Storage locations: selection instead of free text. A location name that does not exist (yet) stays selectable.
  let locs = $state([]);
  const curLoc = $derived(locs.find((l) => sameName(l.name, f.location)) || null);
  const locOptions = $derived.by(() => {
    const names = leavesOf(locs).map((l) => l.name);
    const cur = f.location.trim();
    return cur && !names.some((n) => sameName(n, cur)) ? [cur, ...names] : names;
  });
  const freeHere = $derived(curLoc ? freePlaces(curLoc, spools, s0.id ?? 0) : []);
  // A stock takes one place per spool, next to each other.
  const spoolsHere = $derived(stock ? Math.min(parseInt(f.count), 999) : 1);
  const placeTaken = $derived.by(() => {
    const p = parseInt(f.place);
    return curLoc && curLoc.places > 0 && p > 0 && !fits(freeHere, p, spoolsHere) && p <= curLoc.places;
  });
  const placeFree = $derived(firstFit(freeHere, spoolsHere));
  const usedG = s0.used_g ?? 0;   // since it was last weighed (prints)

  // Scale: offer a stable weight as the gross weight (only if there is a scale).
  let scale = $state(null);
  const scaleG = $derived(scale && scale.calibrated && scale.stable && scale.grams >= 50 ? scale.grams : null);
  const text = (v) => String(v ?? '').trim();
  const usual = $derived(suggestEmpty(spools, f.brand, f.label_g, s0.id ?? 0));
  // New full spool weighed for the first time: empty weight = gross minus label weight. Filled in by itself
  // only if the user's other spools say the same (as on the device, core/empty_weight.cpp): an opened spool
  // can look like a new one, so otherwise the form asks.
  const neverUsed = usedG <= 0 && !(s0.printed_g > 0) && !(s0.gross_g >= 0) && !s0.weigh_needed;
  let emptyAuto = $state('');
  let emptyTouched = false;
  function autoEmpty() {
    if (emptyTouched || !neverUsed || (text(f.empty_g) !== '' && text(f.empty_g) !== emptyAuto)) return;
    const g = fullSpoolEmpty(parseInt(f.gross_g), parseInt(f.label_g), usual);
    emptyAuto = surelyFull(g, usual) ? String(g) : '';
    f.empty_g = emptyAuto;
    f.empty_est = false;
  }
  function setEmpty(g, estimated = false) {
    emptyTouched = true;
    f.empty_g = String(g);
    f.empty_est = estimated;
    ruler = false;
  }
  // Otherwise as a question: the same calculation, and what the user's own spools of this brand weigh.
  const emptySuggest = $derived.by(() => {
    const g = parseInt(f.gross_g) - parseInt(f.label_g);
    return text(f.empty_g) === '' && usedG <= 0 && g >= 30 && g <= maxEmpty(parseInt(f.label_g)) ? g : null;
  });
  const emptyOwn = $derived(text(f.empty_g) === '' || (f.empty_est && usual && !usual.estimated && String(usual.grams) !== text(f.empty_g)) ? usual : null);
  const ownText = $derived(!emptyOwn ? '' : t(emptyOwn.estimated ? 'empty_own_est' : emptyOwn.measured ? 'empty_own_weighed' : 'empty_own', { g: emptyOwn.grams, n: emptyOwn.count }));
  // Weighed, but what it weighs empty is unknown: new, opened, or measure the winding.
  const emptyMissing = $derived(text(f.empty_g) === '' && parseInt(f.gross_g) > 0);
  let ruler = $state(false);
  // Empty spool on the scale (this one or an identical one).
  const emptyScale = $derived(scale?.calibrated && scale.stable && couldBeEmpty(scale.grams, parseInt(f.label_g)) && String(scale.grams) !== text(f.empty_g) ? scale.grams : null);
  function takeEmpty() {
    if (f.archived) { grossTouched = true; f.gross_g = String(emptyScale); }   // used up: remaining weight is 0
    setEmpty(emptyScale);
  }

  // Spool type: the user's own names with an empty weight, plus what the spools in the inventory already provide.
  const ownTypes = $derived(typesFromSpools(spools.filter((s) => s.id !== s0.id), f.brand));
  let chosenType = $state('');
  const typeRows = $derived([
    ...spoolTypes.list.map((x) => ({ key: `t:${x.name}`, g: x.g, saved: true, text: `${x.name} · ${x.g} g` })),
    ...ownTypes.map((x) => ({ key: `o:${x.brand}|${x.label}|${x.g}`, g: x.g, saved: false,
      text: `${x.brand}${x.label > 0 ? ` ${x.label} g` : ''} · ${x.g} g${x.measured ? ` · ${t('type_weighed')}` : x.estimated ? ` · ${t('type_estimated')}` : ''}` })),
  ]);
  const typeKey = $derived.by(() => {
    const same = typeRows.filter((x) => String(x.g) === text(f.empty_g));
    if (same.some((x) => x.key === chosenType)) return chosenType;
    return same.filter((x) => x.saved).length === 1 ? same.find((x) => x.saved).key : '';
  });
  function chooseType(key) {
    chosenType = key;
    const x = typeRows.find((r) => r.key === key);
    if (x) setEmpty(x.g);
  }
  let typeMsg = $state({ ok: true, text: '' });
  const canKeepType = $derived(parseInt(f.empty_g) >= 5 && spoolTypes.loaded && !spoolTypes.list.some((x) => String(x.g) === text(f.empty_g)));
  async function keepType() {
    const g = parseInt(f.empty_g);
    const name = (prompt(t('type_ask', { g }), [f.brand.trim(), f.label_g ? `${f.label_g} g` : ''].filter(Boolean).join(' ')) ?? '').trim().slice(0, 40);
    if (!name) return;
    const r = await saveTypes((list) => withType(list, { name, g }));
    if (r.ok) chosenType = `t:${name}`;
    typeMsg = r.ok ? { ok: true, text: t('type_saved', { name }) } : { ok: false, text: t(r.data.error || 'failed') };
  }

  // Color from the list. The name changes with it, unless somebody has entered one themselves.
  let activeColor = $state(0);
  let autoName = '';
  function pickColor(c) {
    const whole = c.colors.length > 1 || f.colors.length === 1;
    if (whole) {
      f.colors = [...c.colors];
      f.alpha = c.colors.map((_, i) => c.alpha?.[i] ?? 255);
      activeColor = 0;
    } else {
      const i = Math.min(activeColor, f.colors.length - 1);
      f.colors[i] = c.colors[0];
      f.alpha[i] = c.alpha?.[0] ?? 255;
    }
    clear = f.alpha.some((a) => a < 255);
    const now = f.color_name.trim();
    if (whole && c.name && (!now || now === autoName || isPaletteName(now))) f.color_name = autoName = c.name.slice(0, 31);
  }
  function setHex(i, input) {
    f.colors[i] = parseHex(input.value) ?? f.colors[i];
    input.value = f.colors[i];
  }
  let clear = $state(untrack(() => f.alpha.some((a) => a < 255)));   // adjust the opacity?
  const formTags = $derived([f.tag, ...f.tags].map((x) => x.trim().toLowerCase()).filter(Boolean));
  // Stock: several identical, unused spools in one row. Only possible without a tag, weighing and slot.
  const single = $derived(formTags.length > 0 || !!s0.bambu || String(f.gross_g ?? '').trim() !== '' || usedG > 0 || !!s0.weigh_needed || slot !== null);
  const stock = $derived(!single && parseInt(f.count) >= 2);
  let grossTouched = false;
  let fieldError = $state({ field: '', text: '' });
  let error = $state('');
  let dlg;
  let head;

  // Last scanned tag (from the reader on the device), unless it is already entered.
  const scannedTag = $derived.by(() => {
    const d = recentTag();
    return d && !formTags.includes(d.uid) ? d : null;
  });

  // Write tag: only with a saved tag of the spool that is on the reader right now.
  const onReader = $derived(nfc.data && nfc.data.present ? nfc.data : null);
  const storedTags = s0.stored_tags ?? allTags(s0);   // stored_tags: a tag is only being linked in the dialog
  const canWrite = $derived(!isNew && !!onReader?.writable && storedTags.includes(onReader.uid) && formTags.includes(onReader.uid));
  const tagUnsaved = $derived(formTags.some((x) => !storedTags.includes(x)));
  const tagCurrent = $derived(canWrite && onReader.ndef?.format === 'spulwart' && onReader.ndef?.spool_id === s0.id);
  // New spool whose tag is on the reader right now: it is then on the scale, so fill in the weight right away.
  $effect(() => {
    if (!isNew || stock || scaleG === null || !onReader || !formTags.includes(onReader.uid)) return;
    untrack(() => {
      if (grossTouched || text(f.gross_g) !== '') return;
      f.gross_g = String(scaleG);
      autoEmpty();
    });
  });
  let writing = $state(false);
  let writeMsg = $state({ ok: true, text: '' });

  async function writeTag() {
    writing = true;
    writeMsg = { ok: true, text: t('writing') };
    const r = await api('/api/nfc/write', { spool_id: s0.id, uid: onReader.uid });
    writing = false;
    writeMsg = r.ok ? { ok: true, text: t(r.data.with_data ? 'write_ok' : 'write_ok_url_only') }
                    : { ok: false, text: t(r.data.error || 'failed') };
  }

  // Erase the tag on the reader and unlink it from the spool.
  async function eraseTag() {
    const uid = onReader.uid;
    if (!confirm(t('erase_confirm'))) return;
    writing = true;
    writeMsg = { ok: true, text: t('working') };
    const r = await api('/api/nfc/write', { erase: uid });
    writing = false;
    writeMsg = r.ok ? { ok: true, text: t('erase_ok') } : { ok: false, text: t(r.data.error || 'failed') };
    if (!r.ok) return;
    f.tags = f.tags.filter((x) => x !== uid);
    if (f.tag.trim().toLowerCase() === uid) f.tag = f.tags.shift() ?? '';
  }

  // As on the device: base minus consumption since the last weighing. A new gross weight
  // (or "mark as weighed") resets the consumption to 0.
  const rest = $derived.by(() => {
    const g = parseInt(f.gross_g), e = parseInt(f.empty_g), l = parseInt(f.label_g);
    const used = f.weighed || String(f.gross_g ?? '').trim() !== num(s0.gross_g, 0) ? 0 : Math.round(usedG);
    const printed = used > 0 ? ` − ${t('calc_printed', { g: used })}` : '';
    if (!isNaN(g) && !isNaN(e)) return { grams: Math.max(0, g - e - used), about: f.empty_est ? '≈ ' : '', how: `${t('calc_weighed', { g })} − ${t(f.empty_est ? 'calc_empty_est' : 'calc_empty', { g: e })}${printed}` };
    if (isNaN(g) && !isNaN(l)) return { grams: Math.max(0, l - used), how: t('calc_label', { g: l }) + printed };
    return { grams: null, how: t(isNaN(g) ? 'calc_no_label' : 'calc_no_empty') };
  });
  const percent = $derived(rest.grams !== null && parseInt(f.label_g) > 0 ? Math.min(100, (rest.grams / parseInt(f.label_g)) * 100) : null);
  const title = $derived([[f.material, f.subtype].map((x) => x.trim()).filter(Boolean).join(' '), f.brand.trim(), f.color_name.trim()].filter(Boolean).join(' · '));

  // Drying: what the date in the field means right now.
  const dryNow = $derived(f.dried === dayOf(s0.dried) ? s0 : { material: f.material, dried: unixOf(f.dried) });
  const dryLight = $derived(dryState({ ...dryNow, material: f.material }, views.care));

  // Rarely used fields are collapsed; the ones that are set are shown in the row.
  const MORE = ['td', 'nozzle_min_c', 'nozzle_max_c', 'slicer_profile'];
  let more = $state(false);
  let label = $state(false);   // label dialog
  let past = $state(false);    // the tab with the history; what was entered in the form stays meanwhile
  const moreSet = $derived([
    f.nozzle_min_c || f.nozzle_max_c ? `${f.nozzle_min_c || '…'}–${f.nozzle_max_c || '…'} °C` : '',
    f.td ? `TD ${f.td} mm` : '',
    f.slicer_profile.trim(),
  ].filter(Boolean).join(' · '));

  async function save(e) {
    e.preventDefault();
    const body = {};
    for (const k of textFields) body[k] = f[k].trim();
    for (const k of numFields) {
      const v = String(f[k] ?? '').trim();
      body[k] = v === '' ? (k.startsWith('nozzle') ? 0 : -1) : Number(v);
    }
    body.empty_est = f.empty_est && body.empty_g >= 0;
    body.colors = f.colors;
    body.alpha = clear ? f.alpha.map(Number) : [];
    body.td = Number(String(f.td ?? '').replace(',', '.')) || 0;
    body.price = parsePrice(f.price) ?? 0;
    body.tags = f.tags;
    body.count = stock ? parseInt(f.count) : 1;
    body.k = k;
    body.archived = f.archived;
    body.place = curLoc && curLoc.places > 0 ? (parseInt(f.place) || 0) : 0;
    body.out = !!f.location.trim() && f.out;
    if (f.weighed) { body.used_g = 0; body.weigh_needed = false; }
    if (!stock && f.dried !== dayOf(s0.dried)) body.dried = unixOf(f.dried);
    if (f.bambu_unlink) body.bambu = '';
    if (isNew && s0.bambu) body.bambu = s0.bambu;                    // from the Bambu tag that was read
    if (isNew && usedG > 0 && !f.weighed) body.used_g = usedG;       // already used according to the tag
    if (!isNew) body.id = s0.id;
    const r = await api('/api/spool/save', body);
    if (r.ok) { onsaved(r.data); return; }
    if (r.data.error === 'invalid_field') {
      fieldError = { field: r.data.field, text: `${t(r.data.field === 'count' ? 'spool_count' : r.data.field)}: ${t('err_' + r.data.reason)}` };
      error = '';
      if (MORE.includes(r.data.field)) more = true;
    } else {
      fieldError = { field: '', text: '' };
      error = t(r.data.error === 'no_place' ? 'loc_no_place' : r.data.error || 'failed');
    }
  }

  async function remove() {
    const r = await removeSpool(s0);
    if (r?.ok) { ondeleted(s0); return; }
    fieldError = { field: '', text: '' };
    if (r) error = t(r.data.error || 'failed');
  }

  // showModal() puts the focus on the first input field (material). On touch
  // devices that opens the keyboard and the material list right away; for existing
  // spools it is annoying on a PC too. In that case the heading gets the focus.
  onMount(() => {
    loadTypes();
    api('/api/locations').then((r) => { if (r.ok) locs = r.data.locations; });
    const stop = poll(async () => {
      const r = await api('/api/scale', undefined, { timeout: 4000 });
      if (r.ok) scale = r.data.connected ? r.data : null;
    }, 1000);
    dlg.showModal();
    if (!isNew || matchMedia('(pointer: coarse)').matches) head.focus({ preventScroll: true });
    return stop;
  });
</script>

<dialog bind:this={dlg} onclose={onclose}>
  <form onsubmit={save}>
    <div class="dlg-head">
      <Swatches spool={{ colors: f.colors, alpha: clear ? f.alpha.map(Number) : [] }} />
      <div class="who">
        <h2 bind:this={head} tabindex="-1">{isNew ? t('spool_new') : `${t('spool')} ${s0.id}`}{#if slotName}<span class="badge gap">{slotName}</span>{/if}</h2>
        {#if title}<div class="hint">{title}</div>{/if}
      </div>
      <div class="left" title={rest.how}>
        <b>{stock ? `${parseInt(f.count)} × ` : ''}{rest.grams === null ? '–' : `${rest.about ?? ''}${rest.grams} g`}</b>
        <span class="hint">{t('remaining')}{percent === null ? '' : ` · ${Math.round(percent)} %`}</span>
        {#if percent !== null}<span class="meter"><span style="width:{percent}%"></span></span>{/if}
      </div>
      <button type="button" class="sec icon" title={t('close')} aria-label={t('close')} onclick={() => dlg.close()}>
        <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" aria-hidden="true"><path d="M4 4l8 8M12 4l-8 8"/></svg>
      </button>
    </div>
    {#if !isNew}
      <div class="parts" role="tablist">
        {#each [false, true] as p (p)}
          <button type="button" role="tab" aria-selected={past === p} onclick={() => (past = p)}>{t(p ? 'hist_tab' : 'hist_tab_data')}</button>
        {/each}
      </div>
    {/if}
    {#if past}<div class="dlg-body"><SpoolHistory id={s0.id} /></div>{/if}
    <div class="dlg-body" style:display={past ? 'none' : null}>
      <div class="dlg-section">{t('sec_filament')}</div>
      <div class="form-grid">
        <div>
          <label for="material">{t('material')} *</label>
          <input id="material" list="mat-list" maxlength="15" required bind:value={f.material}>
          <datalist id="mat-list">{#each materials as m (m)}<option value={m}></option>{/each}</datalist>
        </div>
        <div><label for="subtype">{t('subtype_short')}</label><input id="subtype" maxlength="23" placeholder={t('subtype_example')} bind:value={f.subtype}></div>
        <div>
          <label for="brand">{t('brand')}</label>
          <input id="brand" list="brand-list" maxlength="31" bind:value={f.brand}>
          <datalist id="brand-list">{#each brands as b (b)}<option value={b}></option>{/each}</datalist>
        </div>
        <div><label for="color_name">{t('color_name')}</label><input id="color_name" maxlength="31" bind:value={f.color_name}></div>
      </div>
      <div class="row colors">
        {#each f.colors as _, i (i)}
          <span class="color">
            <span class="col">
              <span class="code">
                <input id={'color' + i} type="color" aria-label={t('color_n', { n: i + 1 })} onfocus={() => (activeColor = i)} bind:value={f.colors[i]}>
                <input class="hex" maxlength="7" spellcheck="false" autocapitalize="off" aria-label={t('color_code_n', { n: i + 1 })} onfocus={() => (activeColor = i)} value={f.colors[i]} onchange={(e) => setHex(i, e.currentTarget)}>
              </span>
              {#if clear}
                <input type="range" min="0" max="255" bind:value={f.alpha[i]} aria-label={t('opacity')} title={`${t('opacity')} ${Math.round((f.alpha[i] / 255) * 100)} %`}>
              {/if}
            </span>
            {#if f.colors.length > 1}
              <button type="button" class="small sec" title={t('remove')} aria-label={t('remove')} onclick={() => { f.colors.splice(i, 1); f.alpha.splice(i, 1); }}>×</button>
            {/if}
          </span>
        {/each}
        {#if f.colors.length < 4}
          <button type="button" class="small sec" onclick={() => { f.colors.push('#808080'); f.alpha.push(255); }}>{t('add_color')}</button>
        {/if}
        <label class="check"><input type="checkbox" bind:checked={clear}> {t('translucent')}</label>
      </div>
      <ColorList {spools} brand={f.brand} material={f.material} exceptId={s0.id ?? 0} onpick={pickColor} />

      <div class="dlg-section">{t('sec_weight')}</div>
      <div class="form-grid">
        {#if !stock}
          <div><label for="gross_g">{t('weighed_with_spool')}</label><span class="suffix" data-unit="g"><input id="gross_g" type="number" min="0" max="20000" placeholder={t('never')} bind:value={f.gross_g} oninput={() => { grossTouched = true; autoEmpty(); }}></span></div>
        {/if}
        <div><label for="empty_g">{t('empty_weight')}</label><span class="suffix" data-unit="g"><input id="empty_g" type="number" min="0" max="20000" placeholder={t('unknown')} bind:value={f.empty_g} oninput={() => { emptyTouched = true; f.empty_est = false; }}></span></div>
        <div><label for="label_g">{t('label_weight')}</label><span class="suffix" data-unit="g"><input id="label_g" type="number" min="0" max="20000" bind:value={f.label_g} oninput={autoEmpty}></span></div>
        <div class="two">
          <label for="spool_type">{t('type')}</label>
          <select id="spool_type" value={typeKey} onchange={(e) => chooseType(e.currentTarget.value)}>
            <option value="">{t('type_choose')}</option>
            {#if spoolTypes.list.length}<optgroup label={t('types_title')}>{#each typeRows.filter((x) => x.saved) as x (x.key)}<option value={x.key}>{x.text}</option>{/each}</optgroup>{/if}
            {#if ownTypes.length}<optgroup label={t('types_own')}>{#each typeRows.filter((x) => !x.saved) as x (x.key)}<option value={x.key}>{x.text}</option>{/each}</optgroup>{/if}
          </select>
        </div>
        <div><label for="price" title={t('price_full')}>{t('price')}</label><span class="suffix" data-unit={views.currency}><input id="price" inputmode="decimal" maxlength="9" pattern="\d+([.,]\d\d?)?" title={t('price_full')} placeholder={t('unknown')} bind:value={f.price}></span></div>
        {#if !single}<div><label for="count">{t('spool_count')}</label><input id="count" type="number" min="1" max="999" bind:value={f.count}></div>{/if}
        <TypePhoto types={spoolTypes.list} selected={typeKey} onpick={chooseType} />
        {#if !emptyMissing || stock}<div class="full hint">{rest.how}{#if rest.grams !== null}{' = '}<b class="result">{t(stock ? 'calc_rest_each' : 'calc_rest', { g: rest.grams })}</b>{/if}</div>{/if}
        {#if stock}<div class="full hint">{t('stock_hint')}</div>{/if}
        {#if !stock && scaleG !== null && String(scaleG) !== String(f.gross_g)}
          <div class="full"><button type="button" class="small" onclick={() => { grossTouched = true; f.gross_g = String(scaleG); autoEmpty(); }}>{t('from_scale', { g: scaleG })}</button></div>
        {/if}
        {#if emptyAuto && text(f.empty_g) === emptyAuto}<div class="full hint">{t('empty_auto')}</div>{/if}
        {#if emptyMissing && !stock}
          <div class="full callout ask" role="group" aria-label={t('empty_ask')}>
            <b>{t(emptySuggest !== null ? 'empty_ask' : 'empty_missing')}</b>
            <div class="row">
              {#if emptySuggest !== null}<button type="button" class="small" onclick={() => setEmpty(emptySuggest)}>{t('empty_if_new', { g: emptySuggest })}</button>{/if}
              {#if emptyOwn !== null && emptyOwn.grams <= parseInt(f.gross_g)}<button type="button" class="small" onclick={() => setEmpty(emptyOwn.grams, emptyOwn.estimated)}>{t('empty_if_opened', { how: ownText })}</button>{/if}
              {#if parseInt(f.label_g) > 0}<button type="button" class="small sec" aria-expanded={ruler} onclick={() => (ruler = !ruler)}>{t('ruler_open')}</button>{/if}
            </div>
            {#if ruler}<RulerPanel {spools} id={s0.id ?? 0} brand={f.brand} label={f.label_g} gross={f.gross_g} onuse={(g) => setEmpty(g, true)} />
            {:else}<div class="hint">{t('empty_later')}</div>{/if}
          </div>
        {:else if emptyOwn !== null}
          <div class="full"><button type="button" class="small sec" onclick={() => setEmpty(emptyOwn.grams, emptyOwn.estimated)}>{ownText}</button></div>
        {/if}
        {#if f.empty_est && text(f.empty_g) !== ''}<div class="full hint">{t('empty_est_hint')}</div>{/if}
        {#if text(f.empty_g) === '' || f.empty_est}<EmptySpoolsLink full />{/if}
        {#if emptyScale !== null}
          <div class="full"><button type="button" class="small sec" onclick={takeEmpty}>{t('empty_from_scale', { g: emptyScale })}</button></div>
        {/if}
        {#if canKeepType}<div class="full"><button type="button" class="small sec" onclick={keepType}>{t('type_keep')}</button></div>{/if}
        {#if typeMsg.text}<div class={['full msg', typeMsg.ok ? 'ok' : 'err']} role="status">{typeMsg.text}</div>{/if}
      </div>
      {#if !isNew && s0.printed_g > 0}<div class="hint usage-info">{t('printed_total', { g: fmt(s0.printed_g, 1) })}{#if s0.used_at}{' · '}{t('last_used', { d: new Date(s0.used_at * 1000).toLocaleDateString(ui.lang, { day: '2-digit', month: '2-digit', year: 'numeric' }) })}{/if}</div>{/if}
      {#if !isNew && (usedG > 0 || s0.weigh_needed)}
        <div class="usage-info">
          {#if s0.weigh_needed}<div class="callout warn">{t('weigh_needed_hint')}</div>{/if}
          <label class="check"><input type="checkbox" bind:checked={f.weighed}> {t('mark_weighed')}</label>
        </div>
      {/if}

      {#if !stock}
        <div class="dlg-section">{t('sec_drying')}</div>
        <div class="form-grid">
          <div><label for="dried">{t('col_dried')}</label><input id="dried" type="date" max={dayOf(Date.now() / 1000)} bind:value={f.dried}></div>
          <div class="two dry-line">
            <span class={['dry', dryLight]}>{dryText(dryNow, t)}</span>
            {#if f.dried !== dayOf(Date.now() / 1000)}<button type="button" class="small sec" onclick={() => (f.dried = dayOf(Date.now() / 1000))}>{t('care_now')}</button>{/if}
          </div>
          <div class="full hint">{t('care_hint')}</div>
        </div>
      {/if}

      <div class="dlg-section">{t('sec_print')}</div>
      <div class="form-grid">
        <ProfileField {f} bind:k {slot} />
      </div>

      <div class="dlg-section">{t('sec_place')}</div>
      <div class="form-grid">
        <div class="two">
          <label for="location">{t('location')}</label>
          <select id="location" bind:value={f.location}>
            <option value="">{t('loc_none_opt')}</option>
            {#each locOptions as n (n)}<option value={n}>{n}</option>{/each}
          </select>
        </div>
        {#if curLoc && curLoc.places > 0}
          <div><label for="place">{t('loc_place')} (1–{curLoc.places})</label><input id="place" type="number" min="0" max={curLoc.places} bind:value={f.place}></div>
        {/if}
        {#if !stock}<div class={{ two: !(curLoc?.places > 0) }}><label for="tag">{t('tag_short')}</label><input id="tag" maxlength="20" pattern="[0-9a-fA-F]*" placeholder={t('tag_none')} title={t('tag')} bind:value={f.tag}></div>{/if}
        {#if curLoc && curLoc.places > 0}
          <div class="full hint">
            {#if placeTaken}<span class="msg err">{t(stock ? 'loc_stock_taken' : 'loc_place_taken', { n: spoolsHere })}</span>
            {:else if stock && parseInt(f.place) > 0}{t('loc_stock_places', { list: placeText({ place: parseInt(f.place), count: spoolsHere }) })}{' '}
            {:else if stock && freeHere.length && !placeFree}<span class="msg err">{t('loc_stock_no_room', { n: spoolsHere })}</span>{/if}
            {freeHere.length ? t('loc_free_list', { list: ranges(freeHere.slice(0, 30)) }) : t('loc_full')}
            {#if (!(parseInt(f.place) > 0) || (stock && placeTaken)) && placeFree}
              <button type="button" class="small sec gap" onclick={() => (f.place = String(placeFree))}>{t('loc_suggest_place', { n: placeText({ place: placeFree, count: spoolsHere }) })}</button>
            {/if}
          </div>
        {/if}
        {#if f.location.trim()}
          <div class="full"><label class="check"><input type="checkbox" bind:checked={f.out}> {t('loc_out_check')}</label></div>
        {/if}
        {#if f.tags.length}
          <div class="full">
            <span class="label-like">{t('more_tags')}</span>
            {#each f.tags as x, i (x)}
              <div class="row tag-row"><code data-private>{x}</code>
                <button type="button" class="small sec" title={t('remove')} aria-label={t('remove')} onclick={() => f.tags.splice(i, 1)}>×</button></div>
            {/each}
          </div>
        {/if}
      </div>
      {#if scannedTag && !stock}
        <div class="row">
          {#if !f.tag.trim()}
            <button type="button" class="small" onclick={() => (f.tag = scannedTag.uid)}>{t('use_scanned_tag')}: {scannedTag.uid}</button>
          {:else}
            {#if formTags.length < MAX_TAGS}<button type="button" class="small" onclick={() => f.tags.push(scannedTag.uid)}>{t('add_scanned_tag')}: {scannedTag.uid}</button>{/if}
            <button type="button" class="small sec" onclick={() => (f.tag = scannedTag.uid)}>{t('replace_tag')}</button>
          {/if}
          {#if scannedTag.spool && scannedTag.spool.id !== s0.id}<span class="hint">{t('tag_other_spool', { id: scannedTag.spool.id })}</span>{/if}
        </div>
      {/if}
      {#if !isNew && formTags.length}
        <div class="row" style="align-items:center">
          {#if canWrite}
            <button type="button" class="small" disabled={writing} onclick={writeTag}>{t('write_tag')}</button>
            <button type="button" class="small sec" disabled={writing} onclick={eraseTag}>{t('erase_tag')}</button>
            {#if tagCurrent && !writeMsg.text}<span class="hint">{t('write_current')}</span>{/if}
          {:else if tagUnsaved}
            <span class="hint">{t('write_save_first')}</span>
          {:else}
            <span class="hint">{t('write_hint')}</span>
          {/if}
        </div>
        {#if writeMsg.text}<div class={['msg', writeMsg.ok ? 'ok' : 'err']}>{writeMsg.text}</div>{/if}
      {/if}

      {#if !isNew && s0.bambu}
        <div class="bambu-info">
          <div><span class="label-like">{t('bambu_spool')}</span> <code data-private>…{s0.bambu.slice(-8)}</code></div>
          <div class="hint">{t('bambu_spool_hint')}</div>
          <label class="check"><input type="checkbox" bind:checked={f.bambu_unlink}> {t('bambu_unlink')}</label>
        </div>
      {/if}

      <div class="dlg-section">{t('note')}</div>
      <textarea id="note" rows="2" maxlength="159" aria-label={t('note')} bind:value={f.note}></textarea>

      <details bind:open={more}>
        <summary>{t('more_fields')}{#if moreSet && !more}<span class="set">{moreSet}</span>{/if}</summary>
        {#if more}
          <div class="form-grid">
            <div><label for="nmin">{t('nozzle_from')}</label><span class="suffix" data-unit="°C"><input id="nmin" type="number" min="0" max="500" placeholder={t('automatic')} bind:value={f.nozzle_min_c}></span></div>
            <div><label for="nmax">{t('nozzle_to')}</label><span class="suffix" data-unit="°C"><input id="nmax" type="number" min="0" max="500" placeholder={t('automatic')} bind:value={f.nozzle_max_c}></span></div>
            <div class="two"><label for="slicer_profile">{t('profile_name')}</label><input id="slicer_profile" maxlength="47" bind:value={f.slicer_profile}></div>
            <div><label for="td">{t('td')}</label><input id="td" type="number" min="0" max="100" step="0.01" placeholder={t('unknown')} bind:value={f.td}></div>
            <div class="hint td-hint">{t('td_hint')}</div>
          </div>
        {/if}
      </details>
    </div>

    {#if past}<div class="dlg-foot"><button type="button" class="sec" onclick={() => dlg.close()}>{t('close')}</button></div>{/if}
    <div class="dlg-foot" style:display={past ? 'none' : null}>
      <button type="submit">{t('save')}</button>
      <button type="button" class="sec" onclick={() => dlg.close()}>{t('cancel')}</button>
      {#if fieldError.text}<span class="msg err">{fieldError.text}</span>{/if}
      {#if error}<span class="msg err">{error}</span>{/if}
      {#if !isNew}<button type="button" class="sec" onclick={() => (label = true)}>{t('label_one')}</button>{/if}
      <label class="check done"><input type="checkbox" bind:checked={f.archived}> {t('archived')}</label>
      {#if !isNew}<button type="button" class="danger" onclick={remove}>{t('delete')}</button>{/if}
    </div>
  </form>
</dialog>
{#if label}<LabelDialog spools={[s0]} onclose={() => (label = false)} />{/if}

<style>
  .ask .row { margin: 8px 0; flex-wrap: wrap; }
  .parts { display: flex; gap: 4px; padding: 8px 12px 0; }
  .parts button { padding: 7px 14px; border: 1px solid transparent; border-radius: 8px; background: transparent; color: var(--dim); font-size: 14px; }
  .parts button[aria-selected=true] { color: var(--fg); border-color: var(--line); background: var(--bg); }
  .usage-info { display: grid; gap: 6px; margin-top: 10px; }
  .dlg-foot .msg { margin: 0; }
  .dry-line { display: flex; flex-wrap: wrap; align-items: center; gap: 4px 12px; align-self: end; min-height: 38px; }
  .dry.soon { color: var(--warn); }
  .dry.due { color: var(--bad); }
  .bambu-info { display: grid; gap: 4px; margin-top: 10px; }
  .col { display: grid; gap: 4px; }
  .col input[type=range] { width: 100%; margin: 0; }
  .code { display: inline-flex; align-items: center; gap: 6px; }
  .hex { width: 92px; font-family: ui-monospace, monospace; font-size: 14px; }
  .two { grid-column: span 2; }
  .td-hint { grid-column: auto / -1; align-self: end; padding-bottom: 8px; }
  .dlg-head { gap: 12px; padding: 12px 16px; align-items: center; }
  .dlg-head h2 { outline: none; }
  .dlg-head :global(.swatch) { width: 26px; height: 26px; border-radius: 6px; }
  .who { flex: 1; min-width: 0; }
  .who .hint { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .left { display: grid; justify-items: end; line-height: 1.3; min-width: 92px; }
  .left b { font-size: 17px; font-variant-numeric: tabular-nums; }
  .left .meter { width: 100%; }
  .colors { margin-top: 10px; gap: 10px; }
  .colors .check { margin: 0; }
  .color { display: inline-flex; align-items: center; gap: 2px; }
  .result { color: var(--fg); }
  #note { min-height: 0; }
  .done { margin: 0 0 0 auto; }
  details { margin-top: 12px; }
  summary { cursor: pointer; width: fit-content; max-width: 100%; color: var(--dim); font-size: 13px; }
  summary:hover { color: var(--fg); }
  .set { margin-left: 8px; color: var(--fg); }
  .tag-row { margin: 4px 0 0; align-items: center; }
  .label-like { color: var(--dim); font-size: 13px; }
</style>
