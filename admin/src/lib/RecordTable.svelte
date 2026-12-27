<script lang="ts">
  import { untrack } from 'svelte'
  import { apiDelete, apiGet, apiPatch, apiPost, apiRequest, ApiError } from './api'
  import { apiDocs } from './apiDocs'
  import { confirmAction } from './confirm.svelte'
  import CopyButton from './CopyButton.svelte'
  import Drawer from './Drawer.svelte'
  import IconBtn from './IconBtn.svelte'
  import Pager from './Pager.svelte'
  import RecordForm from './RecordForm.svelte'
  import { hrefFor } from './router'
  import { loadSchema as fetchSchema } from './schemas.svelte'
  import { canFilterField, type EntitySchema, type ListPage, type SchemaField } from './types'

  let {
    entity,
    createTick = 0,
    docsTick = 0,
    reloadTick = 0,
  }: {
    entity: string
    createTick?: number
    docsTick?: number
    reloadTick?: number
  } = $props()

  let schema = $state<EntitySchema | null>(null)
  let page = $state<ListPage<Record<string, unknown>> | null>(null)
  let error = $state('')
  let loading = $state(true)
  let cursorStack = $state<string[]>([])
  let after = $state('')
  let filtersOpen = $state(false)
  let filterField = $state('')
  let filterValue = $state<string | number | null>('')
  let filterBool = $state('true')
  let appliedFilter = $state<Record<string, unknown> | null>(null)
  let columnsOpen = $state(false)
  let hiddenColumns = $state<string[]>([])
  let createOpen = $state(false)
  let docsOpen = $state(false)
  let editing = $state<Record<string, unknown> | null>(null)
  let viewing = $state<Record<string, unknown> | null>(null)
  let selected = $state<string[]>([])
  const readOnly = $derived(schema?.type === 'view')
  const apiOff = $derived(schema?.has_api === false)
  const mutationsReady = $derived(Boolean(schema) && schema?.type !== 'view')

  const inferredFields = $derived.by((): SchemaField[] => {
    const names = new Set<string>()
    for (const row of page?.items ?? []) {
      for (const key of Object.keys(row)) names.add(key)
    }
    return [...names].map((name) => ({ id: name, name, type: 'string' }))
  })
  const allColumns = $derived.by(() => {
    const fromSchema = schema?.fields?.filter((field) => !field.hidden) ?? []
    return fromSchema.length > 0 ? fromSchema : inferredFields
  })
  const columns = $derived(allColumns.filter((field) => !hiddenColumns.includes(field.name)))
  const filterable = $derived(
    (schema?.fields?.filter(canFilterField) ?? []).length > 0
      ? (schema?.fields?.filter(canFilterField) ?? [])
      : inferredFields,
  )
  const selectedFilterField = $derived(filterable.find((field) => field.name === filterField) ?? null)

  function columnStorageKey(name: string): string {
    return `mb-admin-columns:${name}`
  }

  function readHiddenColumns(name: string): string[] {
    try {
      const raw = sessionStorage.getItem(columnStorageKey(name))
      if (!raw) return ['created', 'updated']
      const parsed = JSON.parse(raw) as unknown
      return Array.isArray(parsed) ? parsed.filter((item) => typeof item === 'string') : ['created', 'updated']
    } catch {
      return ['created', 'updated']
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

  async function loadSchema(force = false) {
    const record = await fetchSchema(entity, force)
    schema = record.schema
    if (!filterField) {
      const first = record.schema.fields?.find(canFilterField)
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
      if (!filterField && page.items[0]) {
        filterField = Object.keys(page.items[0])[0] ?? ''
      }
      after = nextAfter
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not load records.'
      page = null
    } finally {
      loading = false
    }
  }

  $effect(() => {
    const topic = entity
    if (apiOff) return
    const source = new EventSource(`/api/v1/realtime?topics=${encodeURIComponent(topic)}`, {
      withCredentials: true,
    })
    const refresh = () => {
      void loadPage(after)
    }
    source.addEventListener('change', refresh)
    return () => {
      source.removeEventListener('change', refresh)
      source.close()
    }
  })

  $effect(() => {
    entity
    cursorStack = []
    after = ''
    appliedFilter = null
    filtersOpen = false
    columnsOpen = false
    hiddenColumns = readHiddenColumns(entity)
    createOpen = false
    docsOpen = false
    editing = null
    viewing = null
    selected = []
    filterValue = ''
    void (async () => {
      try {
        await loadSchema()
        if (schema?.has_api === false) {
          page = null
          error = ''
          loading = false
          return
        }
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
      const raw = String(filterValue ?? '').trim()
      if (field.type !== 'bool' && raw === '') {
        error = 'Enter a filter value.'
        return
      }
      appliedFilter = { [field.name]: parseFilterValue(field, raw) }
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

  let handledDocsTick = 0
  $effect(() => {
    if (docsTick === handledDocsTick) return
    handledDocsTick = docsTick
    if (docsTick > 0) docsOpen = true
  })

  let handledReloadTick = 0
  $effect(() => {
    if (reloadTick === handledReloadTick) return
    handledReloadTick = reloadTick
    if (reloadTick === 0) return
    untrack(() => void (async () => {
      try {
        await loadSchema(true)
        if (schema?.has_api !== false) await loadPage(after)
      } catch (err) {
        error = err instanceof ApiError ? err.message : 'Could not reload records.'
      }
    })())
  })

  async function createRecord(payload: { json: Record<string, unknown>; files: Record<string, File[]> }) {
    await savePayload(null, payload)
    createOpen = false
    cursorStack = []
    await loadPage('')
  }

  async function openEdit(row: Record<string, unknown>) {
    try {
      editing = await apiGet<Record<string, unknown>>(
        `/api/v1/entities/${encodeURIComponent(entity)}/${encodeURIComponent(String(row.id))}?decrypt_secrets=1`,
      )
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not load record.'
    }
  }

  async function savePayload(id: string | null, payload: { json: Record<string, unknown>; files: Record<string, File[]> }) {
    const hasFiles = Object.keys(payload.files).length > 0
    const path = id
      ? `/api/v1/entities/${encodeURIComponent(entity)}/${encodeURIComponent(id)}`
      : `/api/v1/entities/${encodeURIComponent(entity)}`
    if (hasFiles) {
      const form = new FormData()
      for (const [key, value] of Object.entries(payload.json)) {
        if (value === null || value === undefined) continue
        form.append(key, typeof value === 'object' ? JSON.stringify(value) : String(value))
      }
      for (const [key, list] of Object.entries(payload.files)) {
        for (const file of list) form.append(key, file)
      }
      await apiRequest(path, { method: id ? 'PATCH' : 'POST', body: form })
    } else if (id) {
      await apiPatch(path, payload.json)
    } else {
      await apiPost(path, payload.json)
    }
  }

  async function updateRecord(payload: { json: Record<string, unknown>; files: Record<string, File[]> }) {
    if (!editing) return
    await savePayload(String(editing.id), payload)
    editing = null
    await loadPage(after)
  }

  async function confirmDelete(ids: string[]) {
    if (!ids.length) return
    const ok = await confirmAction('This cannot be undone.', {
      title: `Delete ${ids.length} record${ids.length === 1 ? '' : 's'}?`,
      confirmLabel: 'Delete',
    })
    if (!ok) return
    try {
      for (const id of ids) {
        await apiDelete(`/api/v1/entities/${encodeURIComponent(entity)}/${encodeURIComponent(id)}`)
      }
      selected = []
      cursorStack = []
      await loadPage('')
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not delete records.'
    }
  }

  function toggleSelected(id: string) {
    selected = selected.includes(id) ? selected.filter((item) => item !== id) : [...selected, id]
  }

  function fileNames(value: unknown): string[] {
    if (Array.isArray(value)) return value.filter((item): item is string => typeof item === 'string' && item.length > 0)
    if (typeof value === 'string' && value) return [value]
    return []
  }

  function cellValue(row: Record<string, unknown>, name: string): string {
    const value = row[name]
    if (value === null || value === undefined || value === '') return '—'
    if (typeof value === 'object') return JSON.stringify(value)
    return String(value)
  }
</script>

<div class="records">
  {#if schema?.has_api === false}
    <div class="card pad form-grid">
      <h3>Records are unavailable</h3>
      <p class="hint-text">
        The REST API for {entity} is turned off, so its record routes return 404, even for admins. Turn on Expose REST
        API in the entity settings to browse records here.
      </p>
      <div>
        <a class="link" href={hrefFor(`/entities/${encodeURIComponent(entity)}/settings`)}>Open entity settings</a>
      </div>
    </div>
  {:else}
  {#if readOnly}
    <p class="muted">View entities are read-only. Records come from the saved SQL query.</p>
  {/if}
  <div class="toolbar">
    <button class="ghost" type="button" onclick={() => (filtersOpen = !filtersOpen)}>
      Filters{appliedFilter ? ' · on' : ''}
    </button>
    <button class="ghost" type="button" onclick={() => (columnsOpen = !columnsOpen)}>
      Columns
    </button>
    {#if mutationsReady}
      <button class="danger" type="button" disabled={selected.length === 0} onclick={() => confirmDelete(selected)}>
        Delete selected
      </button>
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
            {#if mutationsReady}
              <th></th>
            {/if}
            {#each columns as column (column.id)}
              <th>{column.name}</th>
            {/each}
            <th class="row-actions">Actions</th>
          </tr>
        </thead>
        <tbody>
          {#if !page || page.items.length === 0}
            <tr>
              <td colspan={Math.max(columns.length + (mutationsReady ? 2 : 1), 1)}>No records.</td>
            </tr>
          {:else}
            {#each page.items as row (String(row.id))}
              <tr>
                {#if mutationsReady}
                  <td>
                    <input
                      type="checkbox"
                      checked={selected.includes(String(row.id))}
                      onchange={() => toggleSelected(String(row.id))}
                    />
                  </td>
                {/if}
                {#each columns as column (column.id)}
                  <td>
                    {#if column.type === 'file'}
                      {#if fileNames(row[column.name]).length === 0}
                        —
                      {:else}
                        <span class="file-list">
                          {#each fileNames(row[column.name]) as file (file)}
                            <a href={`/api/v1/files/${encodeURIComponent(entity)}/${encodeURIComponent(file)}`} target="_blank" rel="noreferrer">
                              {file}
                            </a>
                          {/each}
                        </span>
                      {/if}
                    {:else}
                      {cellValue(row, column.name)}
                    {/if}
                  </td>
                {/each}
                <td class="row-actions">
                  <IconBtn icon="view" label="View" tone="view" onclick={() => (viewing = row)} />
                  {#if mutationsReady}
                    <IconBtn icon="edit" label="Edit" tone="edit" onclick={() => openEdit(row)} />
                    <IconBtn icon="delete" label="Delete" tone="delete" onclick={() => confirmDelete([String(row.id)])} />
                  {/if}
                </td>
              </tr>
            {/each}
          {/if}
        </tbody>
      </table>
    </div>
    <Pager
      page={cursorStack.length + 1}
      count={page?.items_count ?? 0}
      hasNext={Boolean(page?.has_more)}
      onPrev={prevPage}
      onNext={nextPage}
    />
  {/if}
  {/if}

  <Drawer title={`View ${entity} record`} open={Boolean(viewing)} onClose={() => (viewing = null)}>
    {#if viewing}
      <dl class="record-view">
        {#each Object.entries(viewing) as [key, value] (key)}
          <div>
            <dt>{key}</dt>
            <dd>{cellValue(viewing, key)}</dd>
          </div>
        {/each}
      </dl>
    {/if}
  </Drawer>

  <Drawer title={`Edit ${entity} record`} open={Boolean(editing && schema)} onClose={() => (editing = null)}>
    {#if editing && schema}
      <RecordForm
        {schema}
        record={editing}
        submitLabel="Save changes"
        onSubmit={updateRecord}
        onCancel={() => (editing = null)}
      />
    {/if}
  </Drawer>

  <Drawer title={`New ${entity} record`} open={Boolean(createOpen && schema)} onClose={() => (createOpen = false)}>
    {#if createOpen && schema}
      <RecordForm
        {schema}
        submitLabel="Create record"
        onSubmit={createRecord}
        onCancel={() => (createOpen = false)}
      />
    {/if}
  </Drawer>

  <Drawer title={`${entity} API docs`} open={Boolean(docsOpen && schema)} wide onClose={() => (docsOpen = false)}>
    {#if schema}
      <div class="docs-actions"><CopyButton value={apiDocs(schema)} label="Copy docs" /></div>
      <pre class="docs">{apiDocs(schema)}</pre>
    {/if}
  </Drawer>
</div>

<style>
  .records {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.75rem;
    min-width: 0;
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

  .file-list {
    display: grid;
    gap: 0.15rem;
  }

  .file-list a {
    color: var(--mb-accent);
  }

  .record-view {
    display: grid;
    gap: 0.75rem;
    margin: 0;
  }

  .record-view div {
    display: grid;
    gap: 0.15rem;
  }

  .record-view dt {
    color: var(--mb-muted);
    font-size: 0.8rem;
  }

  .record-view dd {
    margin: 0;
    word-break: break-word;
  }

  .docs-actions {
    display: flex;
    justify-content: flex-end;
    margin-bottom: 0.6rem;
  }

  .docs {
    margin: 0;
    white-space: pre-wrap;
    font-family: var(--mb-mono);
    font-size: 0.85rem;
  }
</style>
