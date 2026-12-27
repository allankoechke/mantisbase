<script lang="ts">
  import { ApiError } from './api'
  import { navigate } from './router'
  import SchemaDialog from './SchemaDialog.svelte'
  import { loadSchemas, schemaState, settingsState } from './schemas.svelte'

  let {
    selected = '',
  }: {
    selected?: string
  } = $props()

  const schemas = $derived(schemaState.items)
  let query = $state('')
  let error = $state('')
  let loading = $state(true)
  let creating = $state(false)

  const filtered = $derived(
    schemas.filter((item) => item.schema.name.toLowerCase().includes(query.trim().toLowerCase())),
  )

  async function load() {
    loading = true
    error = ''
    try {
      await loadSchemas()
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not load entities.'
    } finally {
      loading = false
    }
  }

  $effect(() => {
    schemaState.revision
    void load()
  })
</script>

<div class="pane">
  <div class="pane-head">
    <h2>Entities</h2>
    <button
      class="ghost"
      type="button"
      disabled={settingsState.value?.disableSchemaMutations}
      title={settingsState.value?.disableSchemaMutations ? 'Schema changes are disabled in Settings' : undefined}
      onclick={() => (creating = true)}
    >
      + New
    </button>
  </div>
  <input class="search" type="search" placeholder="Search entities..." bind:value={query} />

  {#if loading}
    <p class="hint">Loading entities…</p>
  {:else if error}
    <p class="error">{error}</p>
  {:else if filtered.length === 0}
    <p class="hint">{schemas.length === 0 ? 'No entities yet.' : 'No matching entities.'}</p>
  {:else}
    <ul>
      {#each filtered as item (item.id)}
        <li>
          <button
            type="button"
            class={['entity', selected === item.schema.name && 'selected']}
            onclick={() => navigate(`/entities/${encodeURIComponent(item.schema.name)}`)}
          >
            <span class="type-icon" aria-hidden="true" title={item.schema.type}>
              {#if item.schema.type === 'auth'}
                <svg viewBox="0 0 24 24"><circle cx="12" cy="8" r="3" /><path d="M5 19c1.5-3 4-4.5 7-4.5S17.5 16 19 19" /></svg>
              {:else if item.schema.type === 'view'}
                <svg viewBox="0 0 24 24"><path d="M2 12s4-7 10-7 10 7 10 7-4 7-10 7S2 12 2 12z" /><circle cx="12" cy="12" r="3" /></svg>
              {:else}
                <svg viewBox="0 0 24 24"><rect x="4" y="5" width="16" height="14" rx="2" /><path d="M4 10h16M9 10v9" /></svg>
              {/if}
            </span>
            <span class="copy">
              <span class="name">{item.schema.name}</span>
              <span class="meta">
                <span class="badge">{item.schema.type}</span>
                <span>{item.schema.fields?.length ?? 0} fields</span>
                {#if item.schema.has_api === false}
                  <span class="badge bad" title="REST API is turned off">no API</span>
                {/if}
              </span>
            </span>
          </button>
        </li>
      {/each}
    </ul>
  {/if}

  {#if creating}
    <SchemaDialog onClose={() => (creating = false)} />
  {/if}
</div>

<style>
  .pane {
    padding: 1rem;
    display: grid;
    gap: 0.75rem;
    align-content: start;
  }

  .pane-head {
    display: flex;
    align-items: center;
    justify-content: space-between;
  }

  h2,
  p {
    margin: 0;
  }

  h2 {
    font-size: 1rem;
  }

  .search {
    width: 100%;
    border: 1px solid var(--mb-border);
    background: var(--mb-bg);
    color: var(--mb-fg);
    border-radius: 8px;
    padding: 0.5rem 0.7rem;
  }

  .ghost {
    border-radius: 8px;
    padding: 0.4rem 0.75rem;
    border: 1px solid var(--mb-border);
    background: var(--mb-bg);
    color: var(--mb-fg);
  }

  ul {
    list-style: none;
    margin: 0;
    padding: 0;
    display: grid;
    gap: 0.35rem;
  }

  .entity {
    width: 100%;
    text-align: left;
    border: 1px solid transparent;
    background: transparent;
    color: inherit;
    border-radius: 8px;
    padding: 0.55rem 0.65rem;
    cursor: pointer;
    display: grid;
    grid-template-columns: 28px minmax(0, 1fr);
    gap: 0.55rem;
    align-items: center;
  }

  .type-icon,
  .type-icon svg {
    width: 18px;
    height: 18px;
    display: block;
    color: var(--mb-accent);
  }

  .type-icon svg {
    fill: none;
    stroke: currentColor;
    stroke-width: 1.8;
    stroke-linecap: round;
    stroke-linejoin: round;
  }

  .copy {
    display: grid;
    gap: 0.2rem;
    min-width: 0;
  }

  .entity:hover,
  .entity.selected {
    background: color-mix(in srgb, var(--mb-accent) 14%, transparent);
    border-color: color-mix(in srgb, var(--mb-accent) 45%, var(--mb-border));
  }

  .name {
    font-weight: 600;
  }

  .badge.bad {
    color: var(--mb-danger);
  }

  .meta {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 0.45rem;
    color: var(--mb-muted);
    font-size: 0.8rem;
  }

  .badge {
    text-transform: uppercase;
    letter-spacing: 0.04em;
    color: var(--mb-accent);
  }

  .hint,
  .error {
    font-size: 0.9rem;
  }

  .hint {
    color: var(--mb-muted);
  }

  .error {
    color: var(--mb-danger);
  }
</style>
