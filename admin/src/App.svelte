<script lang="ts">
  import { onMount } from 'svelte'
  import DashboardLayout from './lib/DashboardLayout.svelte'
  import LoginPage from './pages/LoginPage.svelte'
  import SetupPage from './pages/SetupPage.svelte'
  import { authState, logout, refreshSession } from './lib/auth.svelte'
  import { getHealth } from './lib/api'
  import { applyTheme, readStoredTheme, type ThemeName } from './lib/theme'
  import { matchRoute, navigate, startRouter, subscribeRoute, type RouteMatch } from './lib/router'

  let theme = $state<ThemeName>(readStoredTheme())
  let healthLabel = $state('Checking API…')
  let route = $state<RouteMatch>(matchRoute())

  $effect(() => {
    applyTheme(theme)
  })

  $effect(() => {
    const controller = new AbortController()
    getHealth(controller.signal)
      .then((health) => {
        healthLabel = health.status === 'OK' ? 'API ready' : `API ${health.status}`
      })
      .catch(() => {
        healthLabel = 'API unreachable'
      })
    return () => controller.abort()
  })

  onMount(() => {
    const stopRouter = startRouter()
    const stopSub = subscribeRoute(() => {
      route = matchRoute()
    })
    route = matchRoute()
    void refreshSession()
    return () => {
      stopSub()
      stopRouter()
    }
  })

  $effect(() => {
    if (!authState.ready) return

    if (route.name === 'setup') return

    if (!authState.authenticated && route.name !== 'login') {
      navigate('/login', true)
      return
    }

    if (authState.authenticated && (route.name === 'login' || route.name === 'unknown')) {
      navigate('/entities', true)
    }
  })

  function toggleTheme() {
    theme = theme === 'dark' ? 'light' : 'dark'
  }

  async function handleLogout() {
    await logout()
    navigate('/login', true)
  }
</script>

{#if !authState.ready && route.name !== 'setup'}
  <main class="boot">Checking session…</main>
{:else if route.name === 'setup'}
  <SetupPage />
{:else if route.name === 'login' || !authState.authenticated}
  <LoginPage />
{:else}
  <DashboardLayout {theme} onToggleTheme={toggleTheme} onLogout={handleLogout}>
    {#snippet sidebar()}
      <div class="pane">
        <div class="pane-head">
          <h2>Entities</h2>
          <button class="ghost" type="button" disabled>+ New</button>
        </div>
        <input class="search" type="search" placeholder="Search entities..." disabled />
        <p class="hint">Entity list will appear here.</p>
      </div>
    {/snippet}

    {#snippet header()}
      <div class="title-block">
        <h1>
          {#if route.name === 'entity'}
            Entity '{route.params.name}'
          {:else if route.name === 'logs'}
            Logs
          {:else if route.name === 'admins'}
            Admins
          {:else if route.name === 'settings'}
            Settings
          {:else}
            Select an entity
          {/if}
        </h1>
        <p>{healthLabel}</p>
      </div>
      <button class="primary" type="button" disabled>New Record</button>
    {/snippet}

    <div class="empty-table">
      <p>
        {#if route.name === 'entity'}
          Records for {route.params.name} will appear here.
        {:else}
          No entity selected.
        {/if}
      </p>
    </div>
  </DashboardLayout>
{/if}

<style>
  .pane {
    padding: 1rem;
    display: grid;
    gap: 0.75rem;
  }

  .pane-head,
  .title-block {
    display: flex;
    flex-direction: column;
    gap: 0.15rem;
  }

  .pane-head {
    flex-direction: row;
    align-items: center;
    justify-content: space-between;
  }

  h1,
  h2,
  p {
    margin: 0;
  }

  h1 {
    font-size: 1.15rem;
  }

  h2 {
    font-size: 1rem;
  }

  .title-block {
    flex: 1;
    min-width: 0;
  }

  .title-block p,
  .hint,
  .empty-table p {
    color: var(--mb-muted);
    font-size: 0.9rem;
  }

  .search {
    width: 100%;
    border: 1px solid var(--mb-border);
    background: var(--mb-bg);
    color: var(--mb-fg);
    border-radius: 8px;
    padding: 0.5rem 0.7rem;
  }

  .ghost,
  .primary {
    border-radius: 8px;
    padding: 0.4rem 0.75rem;
    border: 1px solid var(--mb-border);
    background: var(--mb-bg);
    color: var(--mb-fg);
  }

  .primary {
    background: var(--mb-accent);
    border-color: var(--mb-accent);
    color: var(--mb-accent-fg);
    font-weight: 600;
  }

  .empty-table {
    min-height: 280px;
    border: 1px dashed var(--mb-border);
    border-radius: var(--mb-radius);
    display: grid;
    place-items: center;
    background: var(--mb-bg-elevated);
  }

  .boot {
    min-height: 100vh;
    display: grid;
    place-items: center;
    color: var(--mb-muted);
  }

  @media (max-width: 860px) {
    h1 {
      font-size: 1rem;
    }

    .title-block p {
      display: none;
    }
  }
</style>
