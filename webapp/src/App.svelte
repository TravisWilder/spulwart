<script>
  import { onMount } from 'svelte';
  import { api, session, refreshSession } from './lib/api.svelte.js';
  import { ui, t, tLink, setLang } from './lib/i18n.svelte.js';
  import { live, watchLive } from './lib/live.svelte.js';
  import { dot } from './lib/live.js';
  import UpdateBar from './views/UpdateBar.svelte';
  import Login from './views/Login.svelte';
  import Inventory from './views/Inventory.svelte';
  import Storage from './views/Storage.svelte';
  import Overview from './views/Overview.svelte';
  import Status from './views/Status.svelte';
  import Settings from './views/Settings.svelte';
  import Backup from './views/Backup.svelte';
  import { settingsHash, settingsTabs, parseHash } from './lib/route.js';

  const tabs = ['inventory', 'storage', 'overview', 'status', 'settings'];
  let tab = $state('inventory');
  let sub = $state(settingsTabs[0]);   // sub-tab of the settings
  let part = $state('');               // tab in the printer settings, kept until another one is opened

  function go(name) {
    tab = name;
    history.replaceState(null, '', name === 'settings' ? settingsHash(sub, part) : '#' + name);
  }

  const inside = $derived(session.authorized && session.password_set);
  $effect(() => { if (inside) return watchLive(); });

  // Dot next to the name: state as a color and as text (on hover).
  const lamp = $derived(inside ? dot(live.st) : 'unknown');
  const lampText = $derived.by(() => {
    if (!['ok', 'off'].includes(lamp)) return t('live_' + lamp);
    return live.st.printers.map((p) => `${p.name || t('printer')}: ${tLink(p.link)}`).join(' · ') || t('live_no_printer');
  });

  async function changeLang(e) {
    setLang(e.target.value);
    if (session.authorized) await api('/api/config', { lang: ui.lang });
  }

  async function logout() {
    await api('/api/logout', {});
    session.authorized = false;
  }

  onMount(() => {
    document.documentElement.lang = ui.lang;
    refreshSession();
    // Link to a tab (#storage), a sub-tab (#settings/update) or
    // a spool (#spool=17, e.g. from the overview): open it there.
    const onHash = () => {
      const r = parseHash(location.hash, tabs);
      if (!r) return;
      tab = r.tab;
      if (r.sub) sub = r.sub;
      if (r.part) part = r.part;
    };
    onHash();
    addEventListener('hashchange', onHash);
    return () => removeEventListener('hashchange', onHash);
  });
</script>

<header>
  <h1><span class={['lamp', lamp]} role="img" aria-label={lampText} title={lampText}></span>Spulwart</h1>
  <nav>
    {#if session.authorized && session.password_set}
      {#each tabs as name (name)}
        <button class={{ active: tab === name }} onclick={() => go(name)}>{t('nav_' + name)}</button>
      {/each}
    {/if}
  </nav>
  <select value={ui.lang} onchange={changeLang} style="width:auto" aria-label="Sprache / Language">
    <option value="de">Deutsch</option>
    <option value="en">English</option>
  </select>
  {#if session.authorized && session.password_set && !session.open}
    <button class="sec" onclick={logout}>{t('logout')}</button>
  {/if}
  {#if inside}<UpdateBar />{/if}
</header>

<main>
  {#if !session.known}
    <section class="hint">{t('working')}</section>
  {:else if session.password_set && !session.authorized}
    <Login />
  {:else if !session.password_set}
    <!-- Initial setup: only settings and import of the settings -->
    <Settings firstSetup={true} />
    <Backup firstSetup={true} />
  {:else if tab === 'inventory'}
    <Inventory />
  {:else if tab === 'storage'}
    <Storage />
  {:else if tab === 'overview'}
    <Overview />
  {:else if tab === 'status'}
    <Status />
  {:else if tab === 'settings'}
    <Settings firstSetup={false} {sub} {part} />
  {/if}
</main>
