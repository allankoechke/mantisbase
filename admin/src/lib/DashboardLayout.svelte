<script lang="ts">
  import type { Snippet } from 'svelte'
  import Logo from './Logo.svelte'
  import { hrefFor } from './router'

  let {
    theme,
    routeName,
    onToggleTheme,
    onLogout,
    sidebar,
    header,
    children,
  }: {
    theme: 'light' | 'dark'
    routeName: string
    onToggleTheme: () => void
    onLogout: () => void
    sidebar: Snippet
    header: Snippet
    children: Snippet
  } = $props()

  let sidebarOpen = $state(typeof window === 'undefined' ? true : window.innerWidth > 860)

  const entitiesActive = $derived(
    routeName === 'entities' || routeName === 'entity' || routeName === 'entity-settings',
  )

  const links = [
    { name: 'entities', href: '/entities', title: 'Entities', icon: 'entities' },
    { name: 'logs', href: '/logs', title: 'Logs', icon: 'logs' },
    { name: 'admins', href: '/admins', title: 'Admins', icon: 'admins' },
    { name: 'api-keys', href: '/api-keys', title: 'API keys', icon: 'keys' },
    { name: 'oauth', href: '/oauth', title: 'OAuth', icon: 'oauth' },
    { name: 'backups', href: '/backups', title: 'Backups', icon: 'backups' },
    { name: 'settings', href: '/settings', title: 'Settings', icon: 'settings' },
  ] as const

  function isActive(name: string): boolean {
    if (name === 'entities') return entitiesActive
    return routeName === name
  }
</script>

<div class="shell">
  <div class={['layout', sidebarOpen && 'sidebar-open']}>
    <nav class="rail" aria-label="Dashboard">
      <a class="rail-logo" href={hrefFor('/entities')} title="MantisBase">
        <Logo size={28} />
      </a>
      {#each links as link (link.name)}
        <a
          class={['rail-btn', isActive(link.name) && 'active']}
          href={hrefFor(link.href)}
          title={link.title}
          aria-current={isActive(link.name) ? 'page' : undefined}
        >
          <span class="icon" aria-hidden="true">
            {#if link.icon === 'entities'}
              <svg viewBox="0 0 24 24"><path d="M4 7h16M4 12h16M4 17h10" /></svg>
            {:else if link.icon === 'logs'}
              <svg viewBox="0 0 24 24"><path d="M6 5h12v14H6zM9 9h6M9 13h6" /></svg>
            {:else if link.icon === 'admins'}
              <svg viewBox="0 0 24 24"><circle cx="12" cy="8" r="3" /><path d="M5 19c1.5-3 4-4.5 7-4.5S17.5 16 19 19" /></svg>
            {:else if link.icon === 'keys'}
              <svg viewBox="0 0 24 24"><circle cx="8" cy="12" r="3" /><path d="M11 12h9l-2 2 2 2" /></svg>
            {:else if link.icon === 'oauth'}
              <svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="8" /><path d="M4 12h16M12 4c2.5 2.8 2.5 13.2 0 16M12 4c-2.5 2.8-2.5 13.2 0 16" /></svg>
            {:else if link.icon === 'backups'}
              <svg viewBox="0 0 24 24"><path d="M5 7h14v12H5zM8 7V5h8v2M9 13h6" /></svg>
            {:else}
              <svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="3" /><path d="M12 3v2M12 19v2M4.9 6.5l1.4 1.4M17.7 16.1l1.4 1.4M3 12h2M19 12h2M4.9 17.5l1.4-1.4M17.7 7.9l1.4-1.4" /></svg>
            {/if}
          </span>
          <span class="sr-only">{link.title}</span>
        </a>
      {/each}
      <div class="rail-spacer"></div>
      <button class="rail-btn" type="button" title={theme === 'dark' ? 'Light theme' : 'Dark theme'} onclick={onToggleTheme}>
        <span class="icon" aria-hidden="true">
          {#if theme === 'dark'}
            <svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="4" /><path d="M12 3v2M12 19v2M4 12h2M18 12h2M6 6l1.5 1.5M16.5 16.5 18 18M18 6l-1.5 1.5M7.5 16.5 6 18" /></svg>
          {:else}
            <svg viewBox="0 0 24 24"><path d="M16 13a6 6 0 1 1-5-9 7 7 0 0 0 5 9z" /></svg>
          {/if}
        </span>
        <span class="sr-only">Toggle theme</span>
      </button>
      <button class="rail-btn" type="button" title="Log out" onclick={onLogout}>
        <span class="icon" aria-hidden="true">
          <svg viewBox="0 0 24 24"><path d="M10 5H6v14h4M10 12h9M16 8l4 4-4 4" /></svg>
        </span>
        <span class="sr-only">Log out</span>
      </button>
    </nav>

    <aside class="sidebar">
      {@render sidebar()}
    </aside>

    <section class="main">
      <header class="main-header">
        <button class="menu-btn" type="button" onclick={() => (sidebarOpen = !sidebarOpen)}>
          Menu
        </button>
        {@render header()}
      </header>
      <div class="main-body">
        {@render children()}
      </div>
    </section>
  </div>
</div>

<style>
  .shell {
    min-height: 100vh;
    padding: 1.25rem;
    background: color-mix(in srgb, var(--mb-navy) 12%, var(--mb-bg));
  }

  .layout {
    display: grid;
    grid-template-columns: 64px 260px minmax(0, 1fr);
    min-height: calc(100vh - 2.5rem);
    background: var(--mb-bg-elevated);
    border: 1px solid var(--mb-border);
    border-radius: 18px;
    overflow: hidden;
    box-shadow: var(--mb-shadow);
  }

  .rail {
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 0.35rem;
    padding: 0.85rem 0.45rem;
    background: var(--mb-navy);
    color: #f4efe3;
  }

  .rail-logo {
    display: grid;
    place-items: center;
    width: 40px;
    height: 40px;
    margin-bottom: 0.35rem;
  }

  .rail-btn {
    width: 40px;
    height: 40px;
    border: 0;
    border-radius: 10px;
    background: transparent;
    color: inherit;
    cursor: pointer;
    text-decoration: none;
    display: grid;
    place-items: center;
  }

  .rail-btn.active,
  .rail-btn:hover {
    background: rgba(212, 160, 23, 0.18);
    color: var(--mb-gold);
  }

  .icon,
  .icon svg {
    width: 18px;
    height: 18px;
    display: block;
  }

  .icon svg {
    fill: none;
    stroke: currentColor;
    stroke-width: 1.8;
    stroke-linecap: round;
    stroke-linejoin: round;
  }

  .rail-spacer {
    flex: 1;
  }

  .sidebar {
    background: var(--mb-bg-elevated);
    border-right: 1px solid var(--mb-border);
    min-width: 0;
    overflow: auto;
  }

  .main {
    min-width: 0;
    display: flex;
    flex-direction: column;
    background: var(--mb-bg);
  }

  .main-header {
    display: flex;
    align-items: center;
    gap: 0.75rem;
    min-height: 72px;
    padding: 0.85rem 1.25rem;
    border-bottom: 1px solid var(--mb-border);
    background: var(--mb-bg-elevated);
    flex-wrap: wrap;
  }

  .main-body {
    flex: 1;
    min-height: 0;
    padding: 1.1rem 1.25rem 1.25rem;
  }

  .menu-btn {
    display: none;
    border: 1px solid var(--mb-border);
    background: var(--mb-bg);
    color: var(--mb-fg);
    border-radius: 8px;
    padding: 0.35rem 0.7rem;
  }

  .sr-only {
    position: absolute;
    width: 1px;
    height: 1px;
    overflow: hidden;
    clip: rect(0, 0, 0, 0);
  }

  @media (max-width: 860px) {
    .shell {
      padding: 0;
    }

    .layout {
      grid-template-columns: 64px minmax(0, 1fr);
      min-height: 100vh;
      border-radius: 0;
    }

    .sidebar {
      display: none;
      position: absolute;
      top: 0;
      bottom: 0;
      left: 64px;
      width: min(280px, calc(100vw - 64px));
      z-index: 5;
      box-shadow: var(--mb-shadow);
    }

    .layout.sidebar-open .sidebar {
      display: block;
    }

    .menu-btn {
      display: inline-flex;
    }
  }
</style>
