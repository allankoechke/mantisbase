<script lang="ts">
  import { untrack } from 'svelte'
  import { apiDelete, apiGet, ApiError } from './api'
  import { apiDocs } from './apiDocs'
  import ApiKeysPanel from './ApiKeysPanel.svelte'
  import { runBatch, type BatchResult } from './batch'
  import BatchDrawer from './BatchDrawer.svelte'
  import { confirmAction } from './confirm.svelte'
  import CopyButton from './CopyButton.svelte'
  import Drawer from './Drawer.svelte'
  import IconBtn from './IconBtn.svelte'
  import Pager from './Pager.svelte'
  import RecordForm from './RecordForm.svelte'
  import { entityPath, saveRecord } from './records'
  import RecordDetail from './RecordDetail.svelte'
  import RelationLink from './RelationLink.svelte'
  import { openSse, type RealtimeStatus, type SseConnection } from './realtime'
  import { followLink, hrefFor, navigate } from './router'
  import { loadSchema as fetchSchema, schemaState } from './schemas.svelte'
  import FilePreview from './FilePreview.svelte'
  import FilterBuilder from './FilterBuilder.svelte'
  import {
    buildFilter,
    canSort,
    describeFilter,
    MAX_SORT_KEYS,
    mergeInferred,
    newCondition,
    operatorsFor,
    sortParam,
    type FilterCondition,
    type FilterObject,
    type SortKey,
  } from './query'
  import { type EntitySchema, type ListPage, type SchemaField } from './types'

  let {
    entity,
    recordId = '',
    createTick = 0,
    docsTick = 0,
    reloadTick = 0,
  }: {
    entity: string
    recordId?: string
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
  let conditions = $state<FilterCondition[]>([])
  let filterError = $state('')
  let appliedFilter = $state<FilterObject | null>(null)
  let sortKeys = $state<SortKey[]>([])
  let limit = $state(50)
  let inferredFields = $state<SchemaField[]>([])
  let viewProjection = $state(false)
  let requestId = 0
  let columnsOpen = $state(false)
  let hiddenColumns = $state<string[]>([])
  let createOpen = $state(false)
  let docsOpen = $state(false)
  let editing = $state<Record<string, unknown> | null>(null)
  let viewing = $state<{ id: string; row: Record<string, unknown> | null } | null>(null)
  let detailTick = $state(0)
  let expanded = $state<string[]>([])
  let liveStatus = $state<RealtimeStatus>('connecting')
  let liveDetail = $state('')
  let live: SseConnection | null = null
  let selected = $state<string[]>([])
  let keysFor = $state<{ id: string; label: string } | null>(null)
  let batch = $state<{ mode: 'edit' | 'import' | 'result'; ids?: string[]; result?: BatchResult } | null>(null)
  const readOnly = $derived(schema?.type === 'view')
  const apiOff = $derived(schema?.has_api === false)
  const mutationsReady = $derived(Boolean(schema) && schema?.type !== 'view')

  const allColumns = $derived.by(() => {
    const fromSchema = schema?.fields?.filter((field) => !field.hidden) ?? []
    return fromSchema.length > 0 ? fromSchema : inferredFields
  })
  const columns = $derived(allColumns.filter((field) => !hiddenColumns.includes(field.name)))
  const filterable = $derived(allColumns.filter((field) => operatorsFor(field).length > 0))
  const relations = $derived(allColumns.filter((field) => field.foreign_key))
  const liveLabel = $derived(
    { connecting: 'Connecting…', live: 'Live', reconnecting: 'Reconnecting…', offline: 'Offline' }[liveStatus],
  )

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
    viewProjection = true
    void loadPage(after)
  }

  function toggleExpand(name: string) {
    expanded = expanded.includes(name) ? expanded.filter((item) => item !== name) : [...expanded, name]
    void loadPage(after)
  }

  function toggleAllExpand() {
    expanded = expanded.length > 0 ? [] : relations.map((field) => field.name)
    void loadPage(after)
  }

  function toggleSort(field: SchemaField, additive: boolean) {
    const index = sortKeys.findIndex((key) => key.field === field.name)
    const current = sortKeys[index]
    if (additive) {
      if (!current) {
        if (sortKeys.length >= MAX_SORT_KEYS) {
          error = `Sort by at most ${MAX_SORT_KEYS} columns.`
          return
        }
        sortKeys = [...sortKeys, { field: field.name, desc: false }]
      } else if (!current.desc) {
        sortKeys[index].desc = true
      } else {
        sortKeys = sortKeys.filter((key) => key.field !== field.name)
      }
    } else if (!current || sortKeys.length > 1) {
      sortKeys = [{ field: field.name, desc: false }]
    } else if (!current.desc) {
      sortKeys = [{ field: field.name, desc: true }]
    } else {
      sortKeys = []
    }
    resetPage()
  }

  function sortState(name: string): 'ascending' | 'descending' | undefined {
    const key = sortKeys.find((item) => item.field === name)
    return key ? (key.desc ? 'descending' : 'ascending') : undefined
  }

  function resetPage() {
    cursorStack = []
    selected = []
    void loadPage('')
  }

  function applySchema(next: EntitySchema) {
    schema = next
    const names = next.fields?.map((field) => field.name)
    if (names?.length) sortKeys = sortKeys.filter((key) => names.includes(key.field))
    expanded = expanded.filter((name) => next.fields?.some((field) => field.name === name && field.foreign_key && !field.hidden))
  }

  async function loadSchema(force = false) {
    const record = await fetchSchema(entity, force)
    applySchema(record.schema)
  }

  function schemaShape(value: EntitySchema): string {
    return JSON.stringify([value.fields ?? [], value.view_query ?? '', value.has_api !== false])
  }

  // Keep the table in step with changes saved in the entity settings drawer.
  $effect(() => {
    const cached = schemaState.items.find((item) => item.schema.name === entity)?.schema
    if (!cached) return
    untrack(() => {
      const previous = schema
      if (!previous || previous.name !== entity || previous === cached) return
      const changed = schemaShape(previous) !== schemaShape(cached)
      if (!changed) {
        schema = cached
        return
      }
      if (previous.view_query !== cached.view_query) {
        inferredFields = []
        viewProjection = false
        sortKeys = []
        appliedFilter = null
        conditions = []
      }
      applySchema(cached)
      const retyped = new Set(
        (previous.fields ?? [])
          .filter((field) => cached.fields?.some((next) => next.name === field.name && next.type !== field.type))
          .map((field) => field.name),
      )
      const allowed = new Set(filterable.map((field) => field.name).filter((name) => !retyped.has(name)))
      conditions = conditions.filter((condition) => allowed.has(condition.field))
      if (appliedFilter) {
        const kept = Object.entries(appliedFilter).filter(([name]) => allowed.has(name))
        appliedFilter = kept.length ? Object.fromEntries(kept) : null
      }
      if (cached.has_api === false) {
        requestId += 1
        page = null
        error = ''
        loading = false
        return
      }
      resetPage()
    })
  })

  async function loadPage(nextAfter = after) {
    const id = ++requestId
    loading = true
    error = ''
    try {
      const params = new URLSearchParams({ limit: String(limit) })
      if (nextAfter) params.set('after', nextAfter)
      if (appliedFilter) params.set('filter', JSON.stringify(appliedFilter))
      if (sortKeys.length > 0) params.set('sort', sortParam(sortKeys))
      if (columns.length > 0 && columns.length < allColumns.length && (!readOnly || viewProjection)) {
        params.set('fields', columns.map((column) => column.name).join(','))
      }
      const expand = expanded.filter((name) => columns.some((column) => column.name === name))
      if (expand.length > 0) params.set('expand', expand.join(','))
      const next = await apiGet<ListPage<Record<string, unknown>>>(`${entityPath(entity)}?${params}`)
      if (id !== requestId) return
      page = next
      if (!schema?.fields?.length) inferredFields = mergeInferred(inferredFields, next.items)
      after = nextAfter
    } catch (err) {
      if (id !== requestId) return
      error = err instanceof ApiError ? err.message : 'Could not load records.'
      page = null
    } finally {
      if (id === requestId) loading = false
    }
  }

  $effect(() => {
    const topic = entity
    if (apiOff) return
    let timer: ReturnType<typeof setTimeout> | undefined
    let refreshDetail = false
    const refresh = () => {
      clearTimeout(timer)
      timer = setTimeout(() => {
        void loadPage(after)
        if (refreshDetail) detailTick += 1
        refreshDetail = false
      }, 300)
    }
    const connection = openSse([topic], {
      onStatus: (status, detail) => {
        liveStatus = status
        liveDetail = detail
      },
      onEvent: (event) => {
        if (event.type !== 'change') return
        if (viewing && String(event.data.row_id) === viewing.id) {
          if (event.data.action === 'delete') closeDetail()
          else refreshDetail = true
        }
        refresh()
      },
      onReconnect: () => {
        refreshDetail = Boolean(viewing)
        refresh()
      },
    })
    live = connection
    return () => {
      clearTimeout(timer)
      connection.close()
      if (live === connection) live = null
    }
  })

  $effect(() => {
    entity
    cursorStack = []
    after = ''
    appliedFilter = null
    conditions = []
    filterError = ''
    sortKeys = []
    inferredFields = []
    viewProjection = false
    schema = null
    page = null
    filtersOpen = false
    columnsOpen = false
    hiddenColumns = readHiddenColumns(entity)
    createOpen = false
    docsOpen = false
    editing = null
    viewing = null
    expanded = []
    selected = []
    batch = null
    keysFor = null
    void (async () => {
      try {
        await loadSchema()
        if (apiOff) {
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

  $effect(() => {
    const target = recordId
    if (!target) return
    untrack(() => {
      viewing = { id: target, row: null }
    })
  })

  function closeDetail() {
    viewing = null
    if (recordId) navigate(`/entities/${encodeURIComponent(entity)}`, true)
  }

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

  function openFilters() {
    filtersOpen = !filtersOpen
    filterError = ''
    if (filtersOpen && conditions.length === 0 && filterable[0]) conditions = [newCondition(filterable[0])]
  }

  function applyFilter() {
    filterError = ''
    try {
      appliedFilter = buildFilter(conditions, filterable)
      filtersOpen = false
      resetPage()
    } catch (err) {
      filterError = err instanceof Error ? err.message : 'Filter value is not valid.'
    }
  }

  function clearFilter() {
    appliedFilter = null
    conditions = []
    resetPage()
  }

  let handledCreateTick = untrack(() => createTick)
  $effect(() => {
    if (createTick === handledCreateTick) return
    handledCreateTick = createTick
    if (createTick > 0 && schema?.type !== 'view') createOpen = true
  })

  let handledDocsTick = untrack(() => docsTick)
  $effect(() => {
    if (docsTick === handledDocsTick) return
    handledDocsTick = docsTick
    if (docsTick > 0) docsOpen = true
  })

  let handledReloadTick = untrack(() => reloadTick)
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
      editing = await apiGet<Record<string, unknown>>(entityPath(entity, row.id))
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not load record.'
    }
  }

  async function savePayload(id: string | null, payload: { json: Record<string, unknown>; files: Record<string, File[]> }) {
    if (schema) await saveRecord(schema, id, payload)
  }

  async function updateRecord(payload: { json: Record<string, unknown>; files: Record<string, File[]> }) {
    if (!editing) return
    await savePayload(String(editing.id), payload)
    editing = null
    if (viewing) detailTick += 1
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
      if (ids.length === 1) {
        await apiDelete(entityPath(entity, ids[0]))
      } else {
        const result = await runBatch(entity, 'DELETE', ids)
        if (result.failed > 0) batch = { mode: 'result', result }
      }
      selected = []
      cursorStack = []
      await loadPage('')
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not delete records.'
    }
  }

  function batchDone() {
    selected = []
    resetPage()
  }

  function toggleAll() {
    const ids = (page?.items ?? []).map((row) => String(row.id))
    selected = ids.every((id) => selected.includes(id)) ? [] : ids
  }

  function toggleSelected(id: string) {
    selected = selected.includes(id) ? selected.filter((item) => item !== id) : [...selected, id]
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
        <a
          class="link"
          href={hrefFor(`/entities/${encodeURIComponent(entity)}/settings`)}
          onclick={(event) => followLink(event, `/entities/${encodeURIComponent(entity)}/settings`)}
        >Open entity settings</a>
      </div>
    </div>
  {:else}
  {#if readOnly}
    <p class="muted">View entities are read-only. Records come from the saved SQL query.</p>
  {/if}
  <div class="toolbar">
    <button class="ghost" type="button" onclick={openFilters}>
      Filters{appliedFilter ? ' · on' : ''}
    </button>
    <button class="ghost" type="button" onclick={() => (columnsOpen = !columnsOpen)}>
      Columns
    </button>
    {#if relations.length > 0}
      <button class="ghost" type="button" aria-pressed={expanded.length > 0} onclick={toggleAllExpand}>
        Expand relations{expanded.length > 0 ? ' · on' : ''}
      </button>
    {/if}
    {#if mutationsReady}
      <button class="ghost" type="button" onclick={() => (batch = { mode: 'import' })}>Import</button>
      {#if selected.length > 0}
        <button class="ghost" type="button" onclick={() => (batch = { mode: 'edit', ids: [...selected] })}>
          Edit selected ({selected.length})
        </button>
        <button class="danger" type="button" onclick={() => confirmDelete(selected)}>
          Delete selected ({selected.length})
        </button>
      {/if}
    {/if}
    {#if appliedFilter}
      <span class="muted">{describeFilter(appliedFilter)}</span>
      <button class="ghost" type="button" onclick={clearFilter}>Clear</button>
    {/if}
    {#if sortKeys.length > 0}
      <span class="muted">Sorted by {sortKeys.map((key) => `${key.field} ${key.desc ? '↓' : '↑'}`).join(', ')}</span>
      <button
        class="ghost"
        type="button"
        onclick={() => {
          sortKeys = []
          resetPage()
        }}
      >
        Clear sort
      </button>
    {/if}
    <span class={['live', liveStatus]} role="status" title={liveDetail || 'Realtime updates'}>
      <span class="live-dot" aria-hidden="true"></span>
      {liveLabel}{liveStatus === 'offline' && liveDetail ? `: ${liveDetail}` : ''}
      {#if liveStatus === 'offline'}
        <button class="ghost" type="button" onclick={() => live?.reconnect()}>Reconnect</button>
      {/if}
    </span>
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
        {#if column.foreign_key && !hiddenColumns.includes(column.name)}
          <label class="column-toggle expand-toggle">
            <input
              type="checkbox"
              checked={expanded.includes(column.name)}
              onchange={() => toggleExpand(column.name)}
            />
            Expand {column.name}
          </label>
        {/if}
      {/each}
    </div>
  {/if}

  {#if filtersOpen}
    <FilterBuilder
      fields={filterable}
      bind:conditions
      error={filterError}
      onApply={applyFilter}
      onClose={() => (filtersOpen = false)}
    />
  {/if}

  {#if loading && !page}
    <p class="muted">Loading records…</p>
  {:else}
  {#if error}
    <p class="notice bad">{error}</p>
  {/if}
  {#if page || !error}
    <div class="table-card">
      <table>
        <thead>
          <tr>
            {#if mutationsReady}
              <th>
                <input
                  type="checkbox"
                  aria-label="Select all records on this page"
                  checked={Boolean(page?.items.length) && (page?.items ?? []).every((row) => selected.includes(String(row.id)))}
                  onchange={toggleAll}
                />
              </th>
            {/if}
            {#each columns as column (column.id)}
              <th aria-sort={sortState(column.name)}>
                {#if canSort(column)}
                  <button
                    class="sort-btn"
                    type="button"
                    title="Sort. Shift-click to add another sort column."
                    onclick={(event) => toggleSort(column, event.shiftKey)}
                  >
                    {column.name}
                    {#if sortKeys.some((key) => key.field === column.name)}
                      <span class="sort-mark">
                        {sortKeys.find((key) => key.field === column.name)?.desc ? '↓' : '↑'}{sortKeys.length > 1
                          ? sortKeys.findIndex((key) => key.field === column.name) + 1
                          : ''}
                      </span>
                    {/if}
                  </button>
                {:else}
                  {column.name}
                {/if}
              </th>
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
                      <FilePreview {entity} value={row[column.name]} compact />
                    {:else if column.foreign_key}
                      <RelationLink relation={column.foreign_key} value={row[column.name]} />
                    {:else}
                      {cellValue(row, column.name)}
                    {/if}
                  </td>
                {/each}
                <td class="row-actions">
                  <IconBtn icon="view" label="View" tone="view" onclick={() => (viewing = { id: String(row.id), row })} />
                  {#if mutationsReady}
                    {#if schema?.type === 'auth'}
                      <IconBtn
                        icon="key"
                        label="API keys"
                        tone="accent"
                        onclick={() => (keysFor = { id: String(row.id), label: String(row.email || row.id) })}
                      />
                    {/if}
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
      bind:limit
      onLimit={resetPage}
    />
  {/if}
  {/if}
  {/if}

  {#if viewing && schema && !apiOff}
    <RecordDetail
      {schema}
      id={viewing.id}
      fallback={viewing.row}
      refreshTick={detailTick}
      onClose={closeDetail}
      onEdit={(id) => {
        closeDetail()
        void openEdit({ id })
      }}
    />
  {/if}

  <Drawer title={`API keys for ${keysFor?.label ?? ''}`} open={Boolean(keysFor)} xl onClose={() => (keysFor = null)}>
    {#if keysFor}
      <ApiKeysPanel {entity} userId={keysFor.id} userLabel={keysFor.label} />
    {/if}
  </Drawer>

  {#if batch && schema}
    <BatchDrawer
      {schema}
      mode={batch.mode}
      ids={batch.ids ?? []}
      initialResult={batch.result ?? null}
      onClose={() => (batch = null)}
      onDone={batchDone}
    />
  {/if}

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

  .sort-btn {
    border: 0;
    background: transparent;
    color: inherit;
    font-weight: inherit;
    padding: 0;
    cursor: pointer;
  }

  .sort-btn:hover,
  .sort-mark {
    color: var(--mb-accent);
  }

  .column-toggle {
    display: flex;
    align-items: center;
    gap: 0.5rem;
  }

  .expand-toggle {
    margin-left: 1.4rem;
    color: var(--mb-muted);
    font-size: 0.85rem;
  }

  .live {
    margin-left: auto;
    display: inline-flex;
    align-items: center;
    gap: 0.4rem;
    color: var(--mb-muted);
    font-size: 0.8rem;
  }

  .live-dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--mb-muted);
  }

  .live.live .live-dot {
    background: var(--mb-ok);
  }

  .live.offline .live-dot {
    background: var(--mb-danger);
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
