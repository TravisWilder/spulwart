<script>
  // Language of this page; signed in, also the one of the display. Applies at once.
  import { api, session } from '../lib/api.svelte.js';
  import { setLang, ui } from '../lib/i18n.svelte.js';

  let { id = undefined, compact = false } = $props();

  async function change(e) {
    setLang(e.target.value);
    if (session.authorized) await api('/api/config', { lang: ui.lang });
  }
</script>

<select {id} value={ui.lang} onchange={change} class={{ compact }} aria-label={id ? undefined : 'Sprache / Language'}>
  <option value="de">Deutsch</option>
  <option value="en">English</option>
</select>

<style>
  .compact { width: auto; }
</style>
