<script lang="ts">
  import type { Snippet } from 'svelte'
  import Logo from './Logo.svelte'

  let {
    theme,
    onToggleTheme,
    onLogout,
    sidebar,
    header,
    children,
  }: {
    theme: 'light' | 'dark'
    onToggleTheme: () => void
    onLogout: () => void
    sidebar: Snippet
    header: Snippet
    children: Snippet
  } = $props()

  let sidebarOpen = $state(typeof window === 'undefined' ? true : window.innerWidth > 860)
</script>

<div class={['layout', sidebarOpen && 'sidebar-open']}>
  <nav class="rail" aria-label="Dashboard">
    <a class="rail-logo" href="/mb/" title="MantisBase">
      <Logo size={28} />
    </a>
    <a class="rail-btn active" href="/mb/" title="Entities" aria-current="page">
      <span class="icon" aria-hidden="true">▦</span>
      <span class="sr-only">Entities</span>
    </a>
    <button class="rail-btn" type="button" title="Settings" disabled>
      <span class="icon" aria-hidden="true">⚙</span>
      <span class="sr-only">Settings</span>
    </button>
    <div class="rail-spacer"></div>
    <button class="rail-btn" type="button" title={theme === 'dark' ? 'Light theme' : 'Dark theme'} onclick={onToggleTheme}>
      <span class="icon" aria-hidden="true">{theme === 'dark' ? '☀' : '☾'}</span>
      <span class="sr-only">Toggle theme</span>
    </button>
    <button class="rail-btn" type="button" title="Log out" onclick={onLogout}>
      <span class="icon" aria-hidden="true">⎋</span>
      <span class="sr-only">Log out</span>
    </button>
  </nav>

  <aside class="sidebar">
    {@render sidebar()}
  </aside>

  <section class="main">
    <header class="main-header">
      <button class="menu-btn" type="button" onclick={() => (sidebarOpen = !sidebarOpen)}>
        Entities
      </button>
      {@render header()}
    </header>
    <div class="main-body">
      {@render children()}
    </div>
  </section>
</div>

<style>
  .layout {
    display: grid;
    grid-template-columns: 56px 280px minmax(0, 1fr);
    min-height: 100vh;
    background: var(--mb-bg);
  }

  .rail {
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 0.4rem;
    padding: 0.75rem 0.4rem;
    background: var(--mb-navy);
    color: #f4efe3;
    border-right: 1px solid #1b2740;
  }

  .rail-logo {
    display: grid;
    place-items: center;
    width: 40px;
    height: 40px;
    margin-bottom: 0.4rem;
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
  .rail-btn:hover:not(:disabled) {
    background: rgba(212, 160, 23, 0.18);
    color: var(--mb-gold);
  }

  .rail-btn:disabled {
    opacity: 0.45;
    cursor: default;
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
  }

  .main-header {
    display: flex;
    align-items: center;
    gap: 0.75rem;
    min-height: 64px;
    padding: 0.75rem 1.25rem;
    border-bottom: 1px solid var(--mb-border);
    background: var(--mb-bg-elevated);
    flex-wrap: wrap;
  }

  .main-body {
    flex: 1;
    min-height: 0;
    padding: 1.25rem;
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
    .layout {
      grid-template-columns: 56px minmax(0, 1fr);
    }

    .sidebar {
      display: none;
      position: absolute;
      top: 0;
      bottom: 0;
      left: 56px;
      width: min(280px, calc(100vw - 56px));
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
