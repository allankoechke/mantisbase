<script lang="ts">
  import { apiGet, ApiError } from './api'
  import type { EntitySchema, ListPage } from './types'

  let { entity }: { entity: string } = $props()

  let schema = $state<EntitySchema | null>(null)
  let page = $state<ListPage<Record<string, unknown>> | null>(null)
  let error = $state('')
  let loading = $state(true)
  let cursorStack = $state<string[]>([])
  let after = $state('')

  const columns = $derived(schema?.fields?.filter((field) => !field.hidden) ?? [])

  async function loadSchema() {
    const record = await apiGet<{ schema: EntitySchema }>(`/api/v1/schemas/${encodeURIComponent(entity)}`)
    schema = record.schema
  }

  async function loadPage(nextAfter = after) {
    loading = true
    error = ''
    try {
      const params = new URLSearchParams({ limit: '50' })
      if (nextAfter) params.set('after', nextAfter)
      page = await apiGet<ListPage<Record<string, unknown>>>(
        `/api/v1/entities/${encodeURIComponent(entity)}?${params}`,
      )
      after = nextAfter
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not load records.'
      page = null
    } finally {
      loading = false
    }
  }

  $effect(() => {
    entity
    cursorStack = []
    after = ''
    void (async () => {
      try {
        await loadSchema()
        await loadPage('')
      } catch (err) {
        error = err instanceof ApiError ? err.message : 'Could not load entity.'
        loading = false
      }
    })()
  })

  function nextPage() {
    if (!page?.has_more || !page.cursor) return
    cursorStack = [...cursorStack, after]
    void loadPage(page.cursor)
  }

  function prevPage() {
    const previous = cursorStack.at(-1)
    if (previous === undefined) return
    cursorStack = cursorStack.slice(0, -1)
    void loadPage(previous)
  }

  function cellValue(row: Record<string, unknown>, name: string): string {
    const value = row[name]
    if (value === null || value === undefined || value === '') return '—'
    if (typeof value === 'object') return JSON.stringify(value)
    return String(value)
  }
</script>

{#if loading && !page}
  <p class="hint">Loading records…</p>
{:else if error}
  <p class="error">{error}</p>
{:else}
  <div class="table-wrap">
    <table>
      <thead>
        <tr>
          {#each columns as column (column.id)}
            <th>{column.name}</th>
          {/each}
        </tr>
      </thead>
      <tbody>
        {#if !page || page.items.length === 0}
          <tr>
            <td colspan={Math.max(columns.length, 1)}>No records.</td>
          </tr>
        {:else}
          {#each page.items as row (String(row.id))}
            <tr>
              {#each columns as column (column.id)}
                <td>{cellValue(row, column.name)}</td>
              {/each}
            </tr>
          {/each}
        {/if}
      </tbody>
    </table>
  </div>
  <div class="pager">
    <button type="button" onclick={prevPage} disabled={cursorStack.length === 0}>Previous</button>
    <span>
      {page?.items_count ?? 0} rows
      {#if page?.has_more}· more available{/if}
    </span>
    <button type="button" onclick={nextPage} disabled={!page?.has_more}>Next</button>
  </div>
{/if}

<style>
  .table-wrap {
    overflow: auto;
    border: 1px solid var(--mb-border);
    border-radius: var(--mb-radius);
    background: var(--mb-bg-elevated);
  }

  table {
    width: 100%;
    border-collapse: collapse;
    font-size: 0.92rem;
  }

  th,
  td {
    text-align: left;
    padding: 0.65rem 0.75rem;
    border-bottom: 1px solid var(--mb-border);
    white-space: nowrap;
  }

  th {
    color: var(--mb-muted);
    font-weight: 600;
  }

  .pager {
    display: flex;
    align-items: center;
    justify-content: flex-end;
    gap: 0.75rem;
    margin-top: 0.75rem;
  }

  button {
    border: 1px solid var(--mb-border);
    background: var(--mb-bg-elevated);
    color: var(--mb-fg);
    border-radius: 8px;
    padding: 0.35rem 0.7rem;
  }

  button:disabled {
    opacity: 0.45;
  }

  .hint,
  .error {
    margin: 0;
  }

  .hint {
    color: var(--mb-muted);
  }

  .error {
    color: var(--mb-danger);
  }
</style>
