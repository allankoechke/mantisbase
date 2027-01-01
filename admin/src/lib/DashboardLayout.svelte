<script lang="ts">
  import type { Snippet } from 'svelte'
  import Logo from './Logo.svelte'
  import { hrefFor } from './router'

  let {
    theme,
    routeName,
    showSidebar = false,
    onToggleTheme,
    onLogout,
    sidebar,
    header,
    children,
  }: {
    theme: 'light' | 'dark'
    routeName: string
    showSidebar?: boolean
    onToggleTheme: () => void
    onLogout: () => void
    sidebar: Snippet
    header: Snippet
    children: Snippet
  } = $props()

  let sidebarOpen = $state(typeof window === 'undefined' ? true : window.innerWidth > 860)

  const entitiesActive = $derived(
    routeName === 'entities' || routeName === 'entity' || routeName === 'entity-settings' || routeName === 'entity-keys',
  )
  const adminsActive = $derived(routeName === 'admins' || routeName === 'admins-keys')
  const settingsActive = $derived(routeName === 'settings')

  const links = [
    { name: 'entities', href: '/entities', title: 'Entities', icon: 'entities' },
    { name: 'files', href: '/files', title: 'Files', icon: 'files' },
    { name: 'admins', href: '/admins', title: 'Admins', icon: 'admins' },
    { name: 'realtime', href: '/realtime', title: 'Realtime', icon: 'realtime' },
    { name: 'metrics', href: '/metrics', title: 'Metrics', icon: 'metrics' },
    { name: 'logs', href: '/logs', title: 'Logs', icon: 'logs' },
    { name: 'settings', href: '/settings', title: 'Settings', icon: 'settings' },
  ] as const

  function isActive(name: string): boolean {
    if (name === 'entities') return entitiesActive
    if (name === 'admins') return adminsActive
    if (name === 'settings') return settingsActive
    return routeName === name
  }
</script>

<div class="shell">
  <div class={['layout', showSidebar && 'has-sidebar', sidebarOpen && 'sidebar-open']}>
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
            {:else if link.icon === 'files'}
              <svg viewBox="0 0 24 24"><path d="M4 10h16l-2 10H6z" /><path d="M7 10a5 5 0 0 1 10 0" /><path d="M5 14h14" /></svg>
            {:else if link.icon === 'realtime'}
              <svg viewBox="0 0 24 24"><path d="M3 12h4l3-7 4 14 3-7h4" /></svg>
            {:else if link.icon === 'logs'}
              <svg viewBox="0 0 24 24"><path d="M6 5h12v14H6zM9 9h6M9 13h6" /></svg>
            {:else if link.icon === 'metrics'}
              <svg viewBox="0 0 24 24"><path d="M4 20h16M7 16v-5M12 16V6M17 16v-8" /></svg>
            {:else if link.icon === 'admins'}
              <svg viewBox="0 0 24 24"><path d="M12 3l7 3v5c0 4.5-3 8-7 10-4-2-7-5.5-7-10V6z" /><path d="M9 12l2 2 4-4" /></svg>
            {:else}
              <svg viewBox="0 0 24 24">
                <circle cx="12" cy="12" r="3" />
                <path d="M19.4 15a1.7 1.7 0 0 0 .3 1.8l.1.1a2 2 0 1 1-2.8 2.8l-.1-.1a1.7 1.7 0 0 0-1.8-.3 1.7 1.7 0 0 0-1 1.5V21a2 2 0 1 1-4 0v-.1a1.7 1.7 0 0 0-1-1.5 1.7 1.7 0 0 0-1.8.3l-.1.1a2 2 0 1 1-2.8-2.8l.1-.1a1.7 1.7 0 0 0 .3-1.8 1.7 1.7 0 0 0-1.5-1H3a2 2 0 1 1 0-4h.1a1.7 1.7 0 0 0 1.5-1 1.7 1.7 0 0 0-.3-1.8l-.1-.1a2 2 0 1 1 2.8-2.8l.1.1a1.7 1.7 0 0 0 1.8.3H9a1.7 1.7 0 0 0 1-1.5V3a2 2 0 1 1 4 0v.1a1.7 1.7 0 0 0 1 1.5 1.7 1.7 0 0 0 1.8-.3l.1-.1a2 2 0 1 1 2.8 2.8l-.1.1a1.7 1.7 0 0 0-.3 1.8V9c.3.6.9 1 1.5 1H21a2 2 0 1 1 0 4h-.1a1.7 1.7 0 0 0-1.5 1z" />
              </svg>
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

    {#if showSidebar}
      <aside class="sidebar">
        {@render sidebar()}
      </aside>
    {/if}

    <section class="main">
      <header class="main-header">
        {#if showSidebar}
          <button class="menu-btn" type="button" onclick={() => (sidebarOpen = !sidebarOpen)}>
            Menu
          </button>
        {/if}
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
    height: 100vh;
    height: 100dvh;
    overflow: hidden;
    background: var(--mb-bg);
  }

  .layout {
    position: relative;
    display: grid;
    grid-template-columns: 64px minmax(0, 1fr);
    height: 100%;
    min-height: 0;
    background: var(--mb-bg-elevated);
    overflow: hidden;
  }

  .layout.has-sidebar {
    grid-template-columns: 64px 260px minmax(0, 1fr);
  }

  .rail {
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 0.35rem;
    height: 100%;
    min-height: 0;
    overflow: hidden;
    padding: 0.85rem 0.45rem;
    background: var(--mb-rail-bg);
    color: var(--mb-rail-fg);
    border-right: 1px solid var(--mb-rail-border);
    box-shadow: 3px 0 12px rgba(0, 0, 0, 0.35);
    position: relative;
    z-index: 6;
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
    background: color-mix(in srgb, var(--mb-rail-accent) 18%, transparent);
    color: var(--mb-rail-accent);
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
    min-height: 0;
    height: 100%;
    overflow: auto;
  }

  .main {
    min-width: 0;
    min-height: 0;
    height: 100%;
    display: flex;
    flex-direction: column;
    background: var(--mb-bg);
    overflow: hidden;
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
    min-width: 0;
    min-height: 0;
    overflow: auto;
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
    .layout,
    .layout.has-sidebar {
      grid-template-columns: 64px minmax(0, 1fr);
      height: 100%;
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
