<script>
  // Labels with a QR code: paper, fields, preview, print through the browser. The settings are kept on the
  // device for all browsers. While printing, only the labels are shown (app.css, "Labels").
  // Or through Home Assistant (kind "ha"): the device calculates and sends the label (core/label.cpp), the preview
  // draws what it would send, and the display prints with the size and the fields chosen here.
  import { onMount, tick, untrack } from 'svelte';
  import { api } from '../lib/api.svelte.js';
  import { fmt, t } from '../lib/i18n.svelte.js';
  import { FIELDS, HA_LIMIT, HA_ROLLS, ROLLS, SHEETS, labelSize, layout, pages, spoolUrl, validLabel } from '../lib/labels.js';
  import { labelOrder } from '../lib/labelorder.js';
  import { qr, qrPath } from '../lib/qr.js';
  import { loadViews, saveViews, views } from '../lib/views.svelte.js';

  let { spools, onclose } = $props();

  const list = untrack(() => [...spools]);
  let o = $state(validLabel($state.snapshot(views.label)));
  let chosen = $state(list.map((s) => s.id));
  let skip = $state(0);
  let host = $state('');
  let error = $state('');
  let dlg, head;

  const TITLE = { material: 'material', brand: 'brand', color: 'color_name', note: 'note' };
  const ha = $derived(o.kind === 'ha');
  let haOn = $state(false);     // the address of the webhook is stored
  let b = $state({ w: 50, h: 30, fields: [], density: 3 });   // format for Home Assistant, kept apart
  let copies = $state(1);
  let seen = $state(null);      // what the device would send
  let sending = $state(false);
  let note = $state('');
  const use = $derived(ha ? b : o);   // what the inputs change
  const rolls = $derived(ha ? HA_ROLLS : ROLLS);
  const within = (v, [min, max]) => Number(v) >= min && Number(v) <= max;
  const haValid = $derived(within(b.w, HA_LIMIT.w) && within(b.h, HA_LIMIT.h) && within(copies, [1, HA_LIMIT.copies]));

  const isPreset = (w, h, list = ROLLS) => list.some(([a, b]) => a === w && b === h);
  let custom = $state(untrack(() => !isPreset(o.w, o.h)));
  const paper = $derived(o.kind === 'sheet' ? o.sheet : custom ? 'custom' : `${use.w}x${use.h}`);
  function choose(v) {
    if (o.kind === 'sheet') { o.sheet = v; return; }
    custom = v === 'custom';
    if (!custom) [use.w, use.h] = v.split('x').map(Number);
  }
  const toggle = (f) => (use.fields = FIELDS.filter((x) => (x === f) !== use.fields.includes(x)));
  function kind(v) {
    o.kind = v;
    custom = v !== 'sheet' && !isPreset(use.w, use.h, rolls);
    error = note = '';
  }

  // Preview: ask the device, a moment after the last change.
  $effect(() => {
    if (!ha || !haOn || !haValid || !b.fields.length || !first) return;
    const path = `/api/label/preview?spool=${first.id}&w=${Number(b.w)}&h=${Number(b.h)}&fields=${b.fields.join()}`;
    const timer = setTimeout(async () => {
      const r = await api(path);
      if (r.ok) seen = r.data;
    }, 200);
    return () => clearTimeout(timer);
  });

  async function send() {
    sending = true;
    error = '';
    note = t('halabel_sending');
    const format = { w: Number(b.w), h: Number(b.h), fields: $state.snapshot(b.fields), density: Number(b.density) };
    const r = await labelOrder('/api/label/print', { spools: picked.map((s) => s.id), copies: Number(copies), format });
    sending = false;
    note = r.error ? '' : t('halabel_sent', { n: r.sent });
    if (r.error) { error = t(r.error) + (r.sent ? ` ${t('halabel_part', { n: r.sent, t: r.total })}` : ''); return; }
    const kept = await saveViews(() => ({ label: { ...valid, kind: 'ha' } }));
    if (!kept.ok) error = t(kept.data.error || 'failed');
  }

  const valid = $derived(validLabel(o));   // what is typed may be out of range for a moment
  const picked = $derived(list.filter((s) => chosen.includes(s.id)));
  const sheets = $derived(pages(picked, valid, o.kind === 'sheet' ? skip : 0));
  const first = $derived(picked[0] ?? list[0]);
  const size = $derived(ha ? [seen ? seen.width / 8 : 50, seen ? seen.height / 8 : 30] : labelSize(valid));
  const zoom = $derived(Math.min(320 / (size[0] * 3.78), 220 / (size[1] * 3.78)));   // px of the preview

  // The part of the page that is printed lives next to the app, not inside the dialog.
  function toBody(node) {
    document.body.append(node);
    return () => node.remove();
  }
  let printing = $state(false);
  async function print() {
    printing = true;
    const page = document.createElement('style');
    page.textContent = `@page { size: ${o.kind === 'sheet' ? 'A4' : `${valid.w}mm ${valid.h}mm`}; margin: 0; }`;
    document.head.append(page);
    document.body.classList.add('labels');
    addEventListener('afterprint', () => { document.body.classList.remove('labels'); page.remove(); printing = false; }, { once: true });
    saveViews(() => ({ label: valid })).then((r) => { if (!r.ok) error = t(r.data.error || 'failed'); });
    await tick();
    window.print();
  }

  onMount(async () => {
    dlg.showModal();
    head.focus({ preventScroll: true });
    const [r, l] = await Promise.all([api('/api/status'), api('/api/label'), views.loaded ? null : loadViews()]);
    host = r.ok ? r.data.net.hostname : location.hostname;
    o = validLabel($state.snapshot(views.label));
    if (l.ok && l.data.on) {
      haOn = true;
      b = l.data.format;
    } else if (o.kind === 'ha') {
      o.kind = 'roll';
    }
    kind(o.kind);
  });
</script>

{#snippet label(s, x = 0, y = 0)}
  {const l = $derived(layout(s, valid))}
  <div class={['label', l.tall && 'tall']} style="left:{x}mm;top:{y}mm;width:{l.w}mm;height:{l.h}mm;padding:{l.pad}mm;gap:{l.pad}mm">
    {#if l.code && host}
      {const m = $derived(qr(spoolUrl(host, s.id)))}
      <svg viewBox="0 0 {m.length} {m.length}" style="width:{l.code}mm;height:{l.code}mm" shape-rendering="crispEdges" role="img" aria-label={spoolUrl(host, s.id)}><path d={qrPath(m)} /></svg>
    {/if}
    {#if l.lines.length}
      <div class="lines">{#each l.lines as x (x.field)}<div class={x.field} style="font-size:{x.size}mm">{x.text}</div>{/each}</div>
    {/if}
  </div>
{/snippet}

<dialog bind:this={dlg} class="labels-dlg" {onclose}>
  <form onsubmit={(e) => { e.preventDefault(); if (ha) send(); else print(); }}>
    <div class="dlg-head">
      <h2 bind:this={head} tabindex="-1">{list.length === 1 ? `${t('label_one')} #${list[0].id}` : t('labels')}</h2>
      <button type="button" class="sec icon" title={t('close')} aria-label={t('close')} onclick={() => dlg.close()}>
        <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" aria-hidden="true"><path d="M4 4l8 8M12 4l-8 8"/></svg>
      </button>
    </div>
    <div class="dlg-body cols">
      <div class="set">
        <label for="label_kind">{t('label_kind')}</label>
        <select id="label_kind" value={o.kind} onchange={(e) => kind(e.currentTarget.value)}>
          <option value="roll">{t('label_roll')}</option><option value="sheet">{t('label_sheet')}</option>
          {#if haOn}<option value="ha">{t('label_ha')}</option>{/if}
        </select>
        <label for="label_paper">{t('label_size')}</label>
        <select id="label_paper" value={paper} onchange={(e) => choose(e.currentTarget.value)}>
          {#if o.kind === 'sheet'}
            {#each Object.entries(SHEETS) as [k, g] (k)}<option value={k}>{t('label_sheet_n', { n: g.cols * g.rows, w: fmt(g.w, g.w % 1 ? 1 : 0), h: fmt(g.h, g.h % 1 ? 1 : 0) })}</option>{/each}
          {:else}
            {#each rolls as [w, h] (`${w}x${h}`)}<option value={`${w}x${h}`}>{w} × {h} mm</option>{/each}
            <option value="custom">{t('label_custom')}</option>
          {/if}
        </select>
        {#if o.kind !== 'sheet' && custom}
          <div class="pair">
            <div><label for="label_w">{t('label_w')}</label><input id="label_w" type="number" min={ha ? HA_LIMIT.w[0] : 15} max={ha ? HA_LIMIT.w[1] : 200} step="0.1" required bind:value={use.w}></div>
            <div><label for="label_h">{t('label_h')}</label><input id="label_h" type="number" min={ha ? HA_LIMIT.h[0] : 10} max={ha ? HA_LIMIT.h[1] : 280} step="0.1" required bind:value={use.h}></div>
          </div>
        {:else if o.kind === 'sheet'}
          <label for="label_skip">{t('label_skip')}</label>
          <input id="label_skip" type="number" min="0" max={SHEETS[o.sheet].cols * SHEETS[o.sheet].rows - 1} bind:value={skip}>
        {/if}
        {#if ha}
          <div class="pair">
            <div><label for="label_density">{t('label_density')}</label>
              <select id="label_density" bind:value={b.density}>{#each [1, 2, 3, 4, 5] as d (d)}<option value={d}>{d}</option>{/each}</select></div>
            <div><label for="label_copies">{t('label_copies')}</label><input id="label_copies" type="number" min="1" max={HA_LIMIT.copies} required bind:value={copies}></div>
          </div>
        {/if}
        <fieldset>
          <legend>{t('label_fields')}</legend>
          {#each FIELDS as f (f)}
            <label class="check"><input type="checkbox" checked={use.fields.includes(f)} onchange={() => toggle(f)}> {t(TITLE[f] ?? 'label_f_' + f)}</label>
          {/each}
        </fieldset>
      </div>
      <div class="see">
        <div class="cap">{t('label_preview')}</div>
        <div class="preview" style="width:{size[0] * 3.78 * zoom}px;height:{size[1] * 3.78 * zoom}px">
          {#if !ha}
            <div style="transform:scale({zoom});transform-origin:0 0">{@render label(first)}</div>
          {:else if seen}
            <svg class="sent" viewBox="0 0 {seen.width} {seen.height}" role="img" aria-label={t('label_preview')}>
              {#each seen.payload as e, i (i)}
                {#if e.type === 'qrcode'}
                  <path transform="translate({e.x} {e.y}) scale({e.boxsize})" shape-rendering="crispEdges" d={qrPath(qr(e.data))} />
                {:else}
                  <text x={e.align === 'center' ? e.x + e.width / 2 : e.x} y={e.y + e.size * 1.05} font-size={e.size} text-anchor={e.align === 'center' ? 'middle' : 'start'}>{e.value}</text>
                {/if}
              {/each}
            </svg>
          {/if}
        </div>
        {#if list.length > 1}
          <div class="which"><span class="cap">{t('label_which', { n: picked.length, t: list.length })}</span>
            <button type="button" class="small sec" onclick={() => (chosen = list.map((s) => s.id))}>{t('label_all')}</button>
            <button type="button" class="small sec" onclick={() => (chosen = [])}>{t('label_none')}</button></div>
          <div class="list">
            {#each list as s (s.id)}
              <label class="check"><input type="checkbox" value={s.id} bind:group={chosen}> <b>#{s.id}</b> {[s.material, s.subtype, s.brand, s.color_name].filter(Boolean).join(' · ')}</label>
            {/each}
          </div>
        {/if}
      </div>
      <p class="hint wide">{t(ha ? 'label_ha_hint' : 'label_hint')}</p>
    </div>
    <div class="dlg-foot">
      <button type="submit" disabled={!picked.length || !use.fields.length || !host || (ha && (sending || picked.length > HA_LIMIT.spools))}>{t('label_print')}</button>
      <button type="button" class="sec" onclick={() => dlg.close()}>{t('close')}</button>
      {#if !ha}<span class="hint">{sheets.length === 1 ? t('label_page') : t('label_pages', { n: sheets.length })}</span>
      {:else if picked.length > HA_LIMIT.spools}<span class="msg err">{t('label_many')}</span>
      {:else if note}<span class="msg ok" role="status">{note}</span>{/if}
      {#if error}<span class="msg err">{error}</span>{/if}
    </div>
  </form>
</dialog>

{#if printing}
  <div class="print-labels" {@attach toBody}>
    {#each sheets as p, i (i)}
      <div class="page" style="width:{p.w}mm;height:{p.h}mm">{#each p.labels as x (x.spool.id)}{@render label(x.spool, x.x, x.y)}{/each}</div>
    {/each}
  </div>
{/if}

<style>
  .labels-dlg { width: min(820px, 96vw); }
  .cols { display: grid; grid-template-columns: minmax(220px, 300px) minmax(0, 1fr); gap: 4px 24px; }
  .wide { grid-column: 1 / -1; margin: 10px 0 0; }
  .pair { display: grid; grid-template-columns: 1fr 1fr; gap: 10px; }
  fieldset { border: 0; padding: 0; margin: 12px 0 0; }
  legend, .cap { color: var(--dim); font-size: 13px; padding: 0; }
  fieldset .check { margin: 4px 0; }
  .see { min-width: 0; padding-top: 8px; }
  .preview { margin: 6px 0 0; border-radius: 4px; box-shadow: 0 0 0 1px var(--line); background: #fff; overflow: hidden; }
  .sent { display: block; width: 100%; height: 100%; font-family: system-ui, sans-serif; font-weight: 700; fill: #000; }
  .which { display: flex; align-items: center; gap: 8px; margin: 14px 0 4px; }
  .which .cap { margin-right: auto; }
  .list { max-height: 190px; overflow-y: auto; border: 1px solid var(--line); border-radius: 6px; padding: 4px 10px; }
  .list .check { margin: 4px 0; }
  .label { box-sizing: border-box; display: flex; align-items: center; overflow: hidden; background: #fff; color: #000;
    font-family: system-ui, sans-serif; line-height: 1.15; }
  .label.tall { flex-direction: column; justify-content: center; text-align: center; }
  .label svg { flex: none; display: block; }
  .lines { min-width: 0; flex: 1; }
  .tall .lines { flex: none; width: 100%; }
  .lines div { white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .lines .number { font-weight: 700; } .lines .material { font-weight: 600; }
  .page { position: relative; overflow: hidden; break-after: page; }
  .page:last-child { break-after: auto; }
  .page .label { position: absolute; }
  @media (max-width: 700px) { .cols { grid-template-columns: 1fr; } }
</style>
