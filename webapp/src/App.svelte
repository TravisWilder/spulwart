<script>
  import { onMount } from 'svelte';
  import { api, session, refreshSession } from './lib/api.svelte.js';
  import { ui, t, tLink, setLang } from './lib/i18n.svelte.js';
  import { live, watchLive } from './lib/live.svelte.js';
  import { dot } from './lib/live.js';
  import { nextTheme, theme } from './lib/theme.svelte.js';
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
  <button class="sec icon" title={`${t('theme')}: ${t('theme_' + theme.mode)}`} aria-label={`${t('theme')}: ${t('theme_' + theme.mode)}`} onclick={nextTheme}>
    <svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
      {#if theme.mode === 'dark'}<path d="M13.2 9.6A5.6 5.6 0 0 1 6.4 2.8 5.6 5.6 0 1 0 13.2 9.6z" />
      {:else if theme.mode === 'light'}<circle cx="8" cy="8" r="2.8" /><path d="M8 1.6v1.5M8 12.9v1.5M1.6 8h1.5M12.9 8h1.5M3.5 3.5l1 1M11.5 11.5l1 1M12.5 3.5l-1 1M4.5 11.5l-1 1" />
      {:else}<circle cx="8" cy="8" r="5.6" /><path d="M8 2.4v11.2a5.6 5.6 0 0 0 0-11.2z" fill="currentColor" />{/if}
    </svg>
  </button>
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
  {:else if !session.authorized}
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
