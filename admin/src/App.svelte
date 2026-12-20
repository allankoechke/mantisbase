<script lang="ts">
  import { onMount } from 'svelte'
  import DashboardLayout from './lib/DashboardLayout.svelte'
  import EntityList from './lib/EntityList.svelte'
  import EntitySettings from './lib/EntitySettings.svelte'
  import RecordTable from './lib/RecordTable.svelte'
  import LoginPage from './pages/LoginPage.svelte'
  import SetupPage from './pages/SetupPage.svelte'
  import { authState, logout, refreshSession } from './lib/auth.svelte'
  import { apiGet, getHealth } from './lib/api'
  import { applyTheme, readStoredTheme, type ThemeName } from './lib/theme'
  import { hrefFor, matchRoute, navigate, startRouter, subscribeRoute, type RouteMatch } from './lib/router'
  import type { EntitySchema, SchemaRecord } from './lib/types'

  let theme = $state<ThemeName>(readStoredTheme())
  let healthLabel = $state('Checking API…')
  let route = $state<RouteMatch>(matchRoute())
  let createTick = $state(0)
  let entityType = $state<EntitySchema['type'] | ''>('')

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

  $effect(() => {
    const name = route.name === 'entity' || route.name === 'entity-settings' ? route.params.name : ''
    if (!name || !authState.authenticated) {
      entityType = ''
      return
    }
    let cancelled = false
    void apiGet<SchemaRecord>(`/api/v1/schemas/${encodeURIComponent(name)}`)
      .then((record) => {
        if (!cancelled) entityType = record.schema.type
      })
      .catch(() => {
        if (!cancelled) entityType = ''
      })
    return () => {
      cancelled = true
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
      <EntityList selected={route.name === 'entity' || route.name === 'entity-settings' ? route.params.name : ''} />
    {/snippet}

    {#snippet header()}
      <div class="title-block">
        <h1>
          {#if route.name === 'entity'}
            Entity '{route.params.name}' data
          {:else if route.name === 'entity-settings'}
            Entity '{route.params.name}' settings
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
      {#if route.name === 'entity'}
        <a class="ghost" href={hrefFor(`/entities/${encodeURIComponent(route.params.name)}/settings`)}>Entity settings</a>
        {#if entityType && entityType !== 'view'}
          <button class="primary" type="button" onclick={() => (createTick += 1)}>New Record</button>
        {/if}
      {/if}
    {/snippet}

    {#if route.name === 'entity'}
      <RecordTable entity={route.params.name} {createTick} />
    {:else if route.name === 'entity-settings'}
      <EntitySettings entity={route.params.name} />
    {:else}
      <div class="empty-table">
        <p>No entity selected.</p>
      </div>
    {/if}
  </DashboardLayout>
{/if}

<style>
  .title-block {
    display: flex;
    flex-direction: column;
    gap: 0.15rem;
    flex: 1;
    min-width: 0;
  }

  h1,
  p {
    margin: 0;
  }

  h1 {
    font-size: 1.15rem;
  }

  .title-block p,
  .empty-table p {
    color: var(--mb-muted);
    font-size: 0.9rem;
  }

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
