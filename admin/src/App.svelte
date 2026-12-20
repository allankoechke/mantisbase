<script lang="ts">
  import DashboardLayout from './lib/DashboardLayout.svelte'
  import { getHealth } from './lib/api'
  import { applyTheme, readStoredTheme, type ThemeName } from './lib/theme'

  let theme = $state<ThemeName>(readStoredTheme())
  let healthLabel = $state('Checking API…')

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

  function toggleTheme() {
    theme = theme === 'dark' ? 'light' : 'dark'
  }
</script>

<DashboardLayout {theme} onToggleTheme={toggleTheme}>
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
      <h1>Select an entity</h1>
      <p>{healthLabel}</p>
    </div>
    <button class="primary" type="button" disabled>New Record</button>
  {/snippet}

  <div class="empty-table">
    <p>No entity selected.</p>
  </div>
</DashboardLayout>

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

  @media (max-width: 860px) {
    h1 {
      font-size: 1rem;
    }

    .title-block p {
      display: none;
    }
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
</style>
