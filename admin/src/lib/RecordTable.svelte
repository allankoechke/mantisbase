<script lang="ts">
  import { apiGet, apiPost, apiRequest, ApiError } from './api'
  import RecordForm from './RecordForm.svelte'
  import { canFilterField, type EntitySchema, type ListPage, type SchemaField } from './types'

  let {
    entity,
    createTick = 0,
  }: {
    entity: string
    createTick?: number
  } = $props()

  let schema = $state<EntitySchema | null>(null)
  let page = $state<ListPage<Record<string, unknown>> | null>(null)
  let error = $state('')
  let loading = $state(true)
  let cursorStack = $state<string[]>([])
  let after = $state('')
  let filtersOpen = $state(false)
  let filterField = $state('')
  let filterValue = $state('')
  let filterBool = $state('true')
  let appliedFilter = $state<Record<string, unknown> | null>(null)
  let columnsOpen = $state(false)
  let hiddenColumns = $state<string[]>([])
  let createOpen = $state(false)
  const readOnly = $derived(schema?.type === 'view')

  const allColumns = $derived(schema?.fields?.filter((field) => !field.hidden) ?? [])
  const columns = $derived(allColumns.filter((field) => !hiddenColumns.includes(field.name)))
  const filterable = $derived(schema?.fields?.filter(canFilterField) ?? [])
  const selectedFilterField = $derived(filterable.find((field) => field.name === filterField) ?? null)

  function columnStorageKey(name: string): string {
    return `mb-admin-columns:${name}`
  }

  function readHiddenColumns(name: string): string[] {
    try {
      const raw = sessionStorage.getItem(columnStorageKey(name))
      if (!raw) return []
      const parsed = JSON.parse(raw) as unknown
      return Array.isArray(parsed) ? parsed.filter((item) => typeof item === 'string') : []
    } catch {
      return []
    }
  }

  function writeHiddenColumns(name: string, next: string[]) {
    hiddenColumns = next
    try {
      sessionStorage.setItem(columnStorageKey(name), JSON.stringify(next))
    } catch {
      // Column choices still apply for this visit if storage is unavailable.
    }
  }

  function toggleColumn(name: string) {
    const next = hiddenColumns.includes(name)
      ? hiddenColumns.filter((item) => item !== name)
      : [...hiddenColumns, name]
    const visibleCount = allColumns.filter((field) => !next.includes(field.name)).length
    if (visibleCount === 0) return
    writeHiddenColumns(entity, next)
  }

  function parseFilterValue(field: SchemaField, raw: string): unknown {
    if (field.type === 'bool') return filterBool === 'true'
    if (field.type === 'int') return Number.parseInt(raw, 10)
    if (field.type === 'double') return Number.parseFloat(raw)
    if (field.type === 'json') return JSON.parse(raw)
    return raw
  }

  async function loadSchema() {
    const record = await apiGet<{ schema: EntitySchema }>(`/api/v1/schemas/${encodeURIComponent(entity)}`)
    schema = record.schema
    if (!filterField && record.schema.fields) {
      const first = record.schema.fields.find(canFilterField)
      filterField = first?.name ?? ''
    }
  }

  async function loadPage(nextAfter = after) {
    loading = true
    error = ''
    try {
      const params = new URLSearchParams({ limit: '50' })
      if (nextAfter) params.set('after', nextAfter)
      if (appliedFilter) params.set('filter', JSON.stringify(appliedFilter))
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
    appliedFilter = null
    filtersOpen = false
    columnsOpen = false
    hiddenColumns = readHiddenColumns(entity)
    createOpen = false
    filterValue = ''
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

  function applyFilter(event: Event) {
    event.preventDefault()
    const field = selectedFilterField
    if (!field) return
    try {
      if (field.type !== 'bool' && filterValue.trim() === '') {
        error = 'Enter a filter value.'
        return
      }
      appliedFilter = { [field.name]: parseFilterValue(field, filterValue.trim()) }
      cursorStack = []
      filtersOpen = false
      void loadPage('')
    } catch {
      error = 'Filter value is not valid for that field type.'
    }
  }

  function clearFilter() {
    appliedFilter = null
    filterValue = ''
    cursorStack = []
    void loadPage('')
  }

  let handledCreateTick = 0
  $effect(() => {
    if (createTick === handledCreateTick) return
    handledCreateTick = createTick
    if (createTick > 0 && schema?.type !== 'view') createOpen = true
  })

  async function createRecord(payload: { json: Record<string, unknown>; files: Record<string, File[]> }) {
    const hasFiles = Object.keys(payload.files).length > 0
    if (hasFiles) {
      const form = new FormData()
      for (const [key, value] of Object.entries(payload.json)) {
        if (value === null || value === undefined) continue
        form.append(key, typeof value === 'object' ? JSON.stringify(value) : String(value))
      }
      for (const [key, list] of Object.entries(payload.files)) {
        for (const file of list) form.append(key, file)
      }
      await apiRequest(`/api/v1/entities/${encodeURIComponent(entity)}`, { method: 'POST', body: form })
    } else {
      await apiPost(`/api/v1/entities/${encodeURIComponent(entity)}`, payload.json)
    }
    createOpen = false
    cursorStack = []
    await loadPage('')
  }

  function cellValue(row: Record<string, unknown>, name: string): string {
    const value = row[name]
    if (value === null || value === undefined || value === '') return '—'
    if (typeof value === 'object') return JSON.stringify(value)
    return String(value)
  }
</script>

<div class="records">
  <div class="toolbar">
    <button class="ghost" type="button" onclick={() => (filtersOpen = !filtersOpen)}>
      Filters{appliedFilter ? ' · on' : ''}
    </button>
    <button class="ghost" type="button" onclick={() => (columnsOpen = !columnsOpen)}>
      Columns
    </button>
    {#if !readOnly}
      <button class="primary" type="button" onclick={() => (createOpen = true)}>New Record</button>
    {/if}
    {#if appliedFilter}
      <span class="muted">
        {Object.entries(appliedFilter)
          .map(([key, value]) => `${key} = ${JSON.stringify(value)}`)
          .join(', ')}
      </span>
      <button class="ghost" type="button" onclick={clearFilter}>Clear</button>
    {/if}
  </div>

  {#if columnsOpen}
    <div class="card filter-drawer">
      {#each allColumns as column (column.id)}
        <label class="column-toggle">
          <input
            type="checkbox"
            checked={!hiddenColumns.includes(column.name)}
            onchange={() => toggleColumn(column.name)}
          />
          {column.name}
        </label>
      {/each}
    </div>
  {/if}

  {#if filtersOpen}
    <form class="card filter-drawer" onsubmit={applyFilter}>
      <label class="stack-label">
        Field
        <select bind:value={filterField}>
          {#each filterable as field (field.id)}
            <option value={field.name}>{field.name} ({field.type})</option>
          {/each}
        </select>
      </label>
      {#if selectedFilterField?.type === 'bool'}
        <label class="stack-label">
          Value
          <select bind:value={filterBool}>
            <option value="true">true</option>
            <option value="false">false</option>
          </select>
        </label>
      {:else}
        <label class="stack-label">
          Exact value
          <input
            type={selectedFilterField?.type === 'int' || selectedFilterField?.type === 'double' ? 'number' : 'text'}
            bind:value={filterValue}
            placeholder={selectedFilterField?.type === 'date' ? 'YYYY-MM-DDTHH:MM:SS' : 'Equality match'}
          />
        </label>
      {/if}
      <div class="dialog-actions">
        <button class="ghost" type="button" onclick={() => (filtersOpen = false)}>Close</button>
        <button class="primary" type="submit">Apply filter</button>
      </div>
    </form>
  {/if}

  {#if loading && !page}
    <p class="muted">Loading records…</p>
  {:else if error}
    <p class="error-text">{error}</p>
  {:else}
    <div class="table-card">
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
      <button class="ghost" type="button" onclick={prevPage} disabled={cursorStack.length === 0}>Previous</button>
      <span class="muted">
        {page?.items_count ?? 0} rows
        {#if page?.has_more}· more available{/if}
      </span>
      <button class="ghost" type="button" onclick={nextPage} disabled={!page?.has_more}>Next</button>
    </div>
  {/if}

  {#if createOpen && schema}
    <div class="dialog-backdrop">
      <div class="dialog" role="dialog" aria-modal="true" aria-labelledby="create-record-title">
        <h2 id="create-record-title">New {entity} record</h2>
        <RecordForm
          {schema}
          submitLabel="Create record"
          onSubmit={createRecord}
          onCancel={() => (createOpen = false)}
        />
      </div>
    </div>
  {/if}
</div>

<style>
  .records {
    display: grid;
    gap: 0.75rem;
  }

  .filter-drawer {
    padding: 0.9rem;
    display: grid;
    gap: 0.7rem;
    max-width: 420px;
  }

  .column-toggle {
    display: flex;
    align-items: center;
    gap: 0.5rem;
  }
</style>
