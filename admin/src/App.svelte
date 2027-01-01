<script lang="ts">
  import { onMount } from 'svelte'
  import DashboardLayout from './lib/DashboardLayout.svelte'
  import EntityList from './lib/EntityList.svelte'
  import EntitySettings from './lib/EntitySettings.svelte'
  import IconBtn from './lib/IconBtn.svelte'
  import RecordTable from './lib/RecordTable.svelte'
  import SettingsNav from './lib/SettingsNav.svelte'
  import LoginPage from './pages/LoginPage.svelte'
  import SetupPage from './pages/SetupPage.svelte'
  import LogsPage from './pages/LogsPage.svelte'
  import FilesPage from './pages/FilesPage.svelte'
  import RealtimePage from './pages/RealtimePage.svelte'
  import MetricsPage from './pages/MetricsPage.svelte'
  import SettingsPage from './pages/SettingsPage.svelte'
  import AdminsPage from './pages/AdminsPage.svelte'
  import ApiKeysPage from './pages/ApiKeysPage.svelte'
  import OAuthPage from './pages/OAuthPage.svelte'
  import BackupsPage from './pages/BackupsPage.svelte'
  import { authState, logout, refreshSession } from './lib/auth.svelte'
  import { getHealth } from './lib/api'
  import ConfirmDialog from './lib/ConfirmDialog.svelte'
  import AccountMenu from './lib/AccountMenu.svelte'
  import ApiKeysPanel from './lib/ApiKeysPanel.svelte'
  import DemoBanner from './lib/DemoBanner.svelte'
  import { demoEnabled } from './lib/demo'
  import { clearCaches, loadSchema, loadSchemas, loadSettings, patchSettings, schemaState, settingsState } from './lib/schemas.svelte'
  import {
    appearanceState,
    applyAppearance,
    DEFAULT_PALETTE,
    paletteFromSettings,
    themeFromSettings,
  } from './lib/theme.svelte'
  import { hrefFor, matchRoute, navigate, startRouter, subscribeRoute, type RouteMatch } from './lib/router'
  import type { EntitySchema } from './lib/types'

  let healthLabel = $state('Checking API…')
  let healthOk = $state(true)
  let reloadTick = $state(0)
  let route = $state<RouteMatch>(matchRoute())
  let createTick = $state(0)
  let docsTick = $state(0)
  let adminCreateTick = $state(0)
  let keyCreateTick = $state(0)
  let entityType = $state<EntitySchema['type'] | ''>('')

  const currentSchema = $derived(schemaState.items.find((item) => item.schema.name === route.params.name)?.schema)
  const onEntities = $derived(
    route.name === 'entities' || route.name === 'entity' || route.name === 'entity-settings' || route.name === 'entity-keys',
  )
  const onRecords = $derived(route.name === 'entity' || route.name === 'entity-settings')
  const onEntity = $derived(onRecords || route.name === 'entity-keys')
  const entityName = $derived(route.params.name ?? '')
  const recordId = $derived(route.params.record ?? '')
  const onAdmins = $derived(route.name === 'admins' || route.name === 'admins-keys')
  const onSettings = $derived(route.name === 'settings')
  const showSidebar = $derived(onEntities || onSettings)

  const settingsTitles: Record<string, string> = {
    general: 'General',
    smtp: 'SMTP',
    oauth: 'OAuth',
    backups: 'Backups',
    updates: 'Updates',
  }

  $effect(() => {
    const settings = settingsState.value
    if (!settings) {
      applyAppearance(DEFAULT_PALETTE, 'light')
      return
    }
    applyAppearance(paletteFromSettings(settings.adminPalette), themeFromSettings(settings.adminDarkMode))
  })

  $effect(() => {
    const controller = new AbortController()
    const check = () => {
      getHealth(controller.signal)
        .then((health) => {
          healthOk = health.status === 'OK'
          healthLabel = healthOk
            ? 'API ready'
            : `API ${health.status}${health.reason ? `: ${health.reason}` : ''}`
        })
        .catch(() => {
          if (controller.signal.aborted) return
          healthOk = false
          healthLabel = 'API unreachable'
        })
    }
    check()
    const timer = setInterval(check, 30_000)
    return () => {
      clearInterval(timer)
      controller.abort()
    }
  })

  $effect(() => {
    if (authState.authenticated) void loadSettings().catch(() => {})
    else clearCaches()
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
    if (!onRecords) {
      createTick = 0
      docsTick = 0
      reloadTick = 0
    }
    if (route.name !== 'admins' && route.name !== 'admins-keys') {
      adminCreateTick = 0
      keyCreateTick = 0
    }
  })

  $effect(() => {
    if (!authState.ready) return

    if (route.name === 'setup') return

    if (!authState.authenticated && route.name !== 'login') {
      navigate('/login', true)
      return
    }

    if (authState.authenticated && route.path === '/api-keys') {
      navigate('/admins/keys', true)
      return
    }
    if (authState.authenticated && route.path === '/oauth') {
      navigate('/settings/oauth', true)
      return
    }
    if (authState.authenticated && route.path === '/backups') {
      navigate('/settings/backups', true)
      return
    }

    if (authState.authenticated && (route.name === 'login' || route.name === 'unknown')) {
      navigate('/entities', true)
    }
  })

  $effect(() => {
    if (!authState.authenticated || route.name !== 'entities') return
    schemaState.revision
    if (!schemaState.loaded) {
      void loadSchemas().catch(() => {})
      return
    }
    const first = schemaState.items[0]?.schema.name
    if (first) navigate(`/entities/${encodeURIComponent(first)}`, true)
  })

  $effect(() => {
    const name = onEntity ? route.params.name : ''
    if (!name || !authState.authenticated) {
      entityType = ''
      return
    }
    let cancelled = false
    void loadSchema(name)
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
    const settings = settingsState.value
    const nextDark = appearanceState.theme !== 'dark'
    applyAppearance(appearanceState.palette, nextDark ? 'dark' : 'light')
    if (!settings) return
    settings.adminDarkMode = nextDark
    void patchSettings({ adminDarkMode: nextDark }).catch(() => {
      settings.adminDarkMode = !nextDark
      applyAppearance(paletteFromSettings(settings.adminPalette), themeFromSettings(!nextDark))
    })
  }

  async function handleLogout() {
    await logout()
    navigate('/login', true)
  }
</script>

{#if demoEnabled}
  <DemoBanner />
{/if}

{#if !authState.ready && route.name !== 'setup'}
  <main class="boot">Checking session…</main>
{:else if route.name === 'setup'}
  <SetupPage />
{:else if route.name === 'login' || !authState.authenticated}
  <LoginPage />
{:else}
  <DashboardLayout
    theme={appearanceState.theme}
    routeName={route.name}
    {showSidebar}
    onToggleTheme={toggleTheme}
    onLogout={handleLogout}
  >
    {#snippet sidebar()}
      {#if onSettings}
        <SettingsNav section={route.params.section ?? 'general'} />
      {:else}
        <EntityList selected={onEntity ? route.params.name : ''} />
      {/if}
    {/snippet}

    {#snippet header()}
      <div class="title-block">
        <nav class="crumbs" aria-label="Breadcrumb">
          <a href={hrefFor('/entities')}>Dashboard</a>
          <span>›</span>
          {#if onEntity}
            <a href={hrefFor('/entities')}>Entities</a>
            <span>›</span>
            <a href={hrefFor(`/entities/${encodeURIComponent(route.params.name)}`)}>{route.params.name}</a>
            {#if route.name === 'entity-keys'}
              <span>›</span>
              <span>API keys</span>
            {/if}
          {:else if onSettings}
            <a href={hrefFor('/settings')}>Settings</a>
            <span>›</span>
            <span>{settingsTitles[route.params.section ?? 'general'] ?? 'General'}</span>
          {:else if onAdmins}
            <a href={hrefFor('/admins')}>Admins</a>
            <span>›</span>
            <span>{route.name === 'admins-keys' ? 'API keys' : 'Accounts'}</span>
          {:else if route.name === 'logs'}
            <span>Logs</span>
          {:else if route.name === 'files'}
            <span>Files</span>
          {:else if route.name === 'realtime'}
            <span>Realtime</span>
          {:else if route.name === 'metrics'}
            <span>Metrics</span>
          {:else}
            <span>Entities</span>
          {/if}
        </nav>
        <h1>
          {#if onRecords}
            {route.params.name}
          {:else if route.name === 'entity-keys'}
            {route.params.name} API keys
          {:else if onSettings}
            {settingsTitles[route.params.section ?? 'general'] ?? 'Settings'}
          {:else if route.name === 'admins-keys'}
            API keys
          {:else if route.name === 'admins'}
            Admins
          {:else if route.name === 'logs'}
            Logs
          {:else if route.name === 'files'}
            Files
          {:else if route.name === 'realtime'}
            Realtime
          {:else if route.name === 'metrics'}
            Metrics
          {:else}
            Select an entity
          {/if}
        </h1>
        <p class={['health', !healthOk && 'health-bad']} role="status">{healthLabel}</p>
      </div>
      {#if onRecords}
        <div class="entity-actions">
          <IconBtn icon="reload" label="Reload" onclick={() => (reloadTick += 1)} />
          <IconBtn
            icon="settings"
            label="Configure"
            tone="accent"
            onclick={() => navigate(`/entities/${encodeURIComponent(route.params.name)}/settings`)}
          />
          <IconBtn icon="docs" label="API docs" tone="view" onclick={() => (docsTick += 1)} />
          {#if entityType && entityType !== 'view' && currentSchema?.has_api !== false}
            <button class="primary" type="button" onclick={() => (createTick += 1)}>+ New Record</button>
          {/if}
        </div>
      {/if}
      {#if authState.user}
        <AccountMenu user={authState.user} onLogout={handleLogout} />
      {/if}
    {/snippet}

    {#if onEntity && currentSchema?.type === 'auth' && currentSchema.has_api !== false}
      <div class="tabs-bar entity-tabs">
        <nav class="tabs" aria-label="Entity views">
          <a class={['tab', onRecords && 'active']} aria-current={onRecords ? 'page' : undefined} href={hrefFor(`/entities/${encodeURIComponent(route.params.name)}`)}>Records</a>
          <a class={['tab', route.name === 'entity-keys' && 'active']} aria-current={route.name === 'entity-keys' ? 'page' : undefined} href={hrefFor(`/entities/${encodeURIComponent(route.params.name)}/keys`)}>API keys</a>
        </nav>
      </div>
    {/if}

    {#if onRecords}
      <RecordTable entity={entityName} {recordId} {createTick} {docsTick} {reloadTick} />
      {#if route.name === 'entity-settings'}
        <EntitySettings
          entity={entityName}
          onClose={() => navigate(`/entities/${encodeURIComponent(route.params.name)}`, true)}
        />
      {/if}
    {:else if route.name === 'entity-keys'}
      <ApiKeysPanel entity={route.params.name} />
    {:else if route.name === 'logs'}
      <LogsPage />
    {:else if route.name === 'files'}
      <FilesPage />
    {:else if route.name === 'realtime'}
      <RealtimePage />
    {:else if route.name === 'metrics'}
      <MetricsPage />
    {:else if route.name === 'settings' && route.params.section === 'oauth'}
      <OAuthPage />
    {:else if route.name === 'settings' && (route.params.section === 'backups' || route.params.section === 'updates')}
      <BackupsPage section={route.params.section} />
    {:else if route.name === 'settings'}
      <SettingsPage section={route.params.section ?? 'general'} />
    {:else if onAdmins}
      <div class="sys-page">
        <div class="tabs-bar">
          <nav class="tabs" aria-label="Admin views">
            <a class={['tab', route.name === 'admins' && 'active']} aria-current={route.name === 'admins' ? 'page' : undefined} href={hrefFor('/admins')}>Accounts</a>
            <a class={['tab', route.name === 'admins-keys' && 'active']} aria-current={route.name === 'admins-keys' ? 'page' : undefined} href={hrefFor('/admins/keys')}>API keys</a>
          </nav>
          <span class="spacer"></span>
          {#if route.name === 'admins-keys'}
            <button class="primary" type="button" onclick={() => (keyCreateTick += 1)}>Create API key</button>
          {:else}
            <button
              class="primary"
              type="button"
              disabled={Boolean(settingsState.value?.disableAdminRegistration)}
              title={settingsState.value?.disableAdminRegistration ? 'Admin registration is disabled in settings.' : undefined}
              onclick={() => (adminCreateTick += 1)}
            >
              New admin
            </button>
          {/if}
        </div>
        {#if route.name === 'admins-keys'}
          <ApiKeysPage createTick={keyCreateTick} />
        {:else}
          <AdminsPage createTick={adminCreateTick} />
        {/if}
      </div>
    {:else}
      <div class="empty-table">
        <p>Select an entity from the list, or create a new one.</p>
      </div>
    {/if}
  </DashboardLayout>
  <ConfirmDialog />
{/if}

<style>
  .title-block {
    display: flex;
    flex-direction: column;
    gap: 0.12rem;
    flex: 1;
    min-width: 0;
  }

  .crumbs {
    display: flex;
    gap: 0.35rem;
    color: var(--mb-muted);
    font-size: 0.78rem;
  }

  .crumbs a {
    color: inherit;
    text-decoration: none;
  }

  h1,
  p {
    margin: 0;
  }

  h1 {
    font-size: 1.35rem;
  }

  .title-block p,
  .empty-table p {
    color: var(--mb-muted);
    font-size: 0.9rem;
  }

  .title-block .health-bad {
    display: block;
    color: var(--mb-danger);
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

  .entity-actions {
    display: flex;
    align-items: center;
    gap: 0.45rem;
    flex-wrap: wrap;
  }

  .entity-tabs {
    margin-bottom: 0.75rem;
  }

  @media (max-width: 860px) {
    h1 {
      font-size: 1rem;
    }

    .title-block p,
    .crumbs {
      display: none;
    }
  }
</style>
