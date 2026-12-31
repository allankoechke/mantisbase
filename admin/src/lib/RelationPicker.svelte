<script lang="ts">
  import { apiGet, errorMessage } from './api'
  import { entityPath, labelField, type RecordRow } from './records'
  import { loadSchema } from './schemas.svelte'
  import type { EntitySchema, ListPage, SchemaField } from './types'

  let {
    entity,
    column = 'id',
    value = $bindable(''),
    label,
    required = false,
  }: {
    entity: string
    column?: string
    value: string
    label: string
    required?: boolean
  } = $props()

  let schema = $state<EntitySchema | null>(null)
  let query = $state('')
  let open = $state(false)
  let options = $state<RecordRow[]>([])
  let selected = $state<RecordRow | null>(null)
  let error = $state('')
  let loading = $state(false)

  const display = $derived(labelField(schema)?.name)
  const keyField = $derived(schema?.fields?.find((field: SchemaField) => field.name === column))
  const projection = $derived([...new Set(['id', column, ...(display ? [display] : [])])].join(','))

  function text(row: RecordRow): string {
    const key = String(row[column] ?? '')
    const name = display ? row[display] : undefined
    return typeof name === 'string' && name && name !== key ? `${name} (${key})` : key
  }

  function likeTerm(search: string): string {
    let wildcards = 0
    let term = ''
    for (const ch of search.replace(/%/g, '').slice(0, 120)) {
      if (ch === '_' && ++wildcards > 6) break
      term += ch
    }
    return term
  }

  function keyFilter(raw: string): Record<string, unknown> | null {
    if (keyField?.type === 'int' || keyField?.type === 'double') {
      const parsed = Number(raw)
      return Number.isFinite(parsed) ? { [column]: { eq: parsed } } : null
    }
    return { [column]: { eq: raw } }
  }

  $effect(() => {
    const name = entity
    let cancelled = false
    loadSchema(name)
      .then((record) => {
        if (!cancelled) schema = record.schema
      })
      .catch((err) => {
        if (!cancelled) error = errorMessage(err, `Could not load ${name}.`)
      })
    return () => {
      cancelled = true
    }
  })

  $effect(() => {
    const current = value
    if (!schema || !current) {
      selected = null
      return
    }
    const known = options.find((row) => String(row[column]) === current)
    if (known) {
      selected = known
      return
    }
    const filter = keyFilter(current)
    if (!filter) return
    const params = new URLSearchParams({ limit: '1', filter: JSON.stringify(filter), fields: projection })
    const controller = new AbortController()
    apiGet<ListPage<RecordRow>>(`${entityPath(entity)}?${params}`, controller.signal)
      .then((page) => (selected = page.items[0] ?? null))
      .catch(() => {})
    return () => controller.abort()
  })

  $effect(() => {
    if (!open || !schema) return
    const search = query.trim()
    const params = new URLSearchParams({ limit: '20', fields: projection })
    if (search) {
      const target = display ?? (keyField?.type === 'string' ? column : '')
      const filter = target
        ? { [target]: { like: `%${likeTerm(search)}%` } }
        : keyFilter(search)
      if (filter) params.set('filter', JSON.stringify(filter))
    }
    const controller = new AbortController()
    loading = true
    const timer = setTimeout(() => {
      apiGet<ListPage<RecordRow>>(`${entityPath(entity)}?${params}`, controller.signal)
        .then((page) => {
          options = page.items
          error = ''
        })
        .catch((err) => {
          if (!controller.signal.aborted) error = errorMessage(err, 'Search failed.')
        })
        .finally(() => {
          if (!controller.signal.aborted) loading = false
        })
    }, search ? 250 : 0)
    return () => {
      clearTimeout(timer)
      controller.abort()
    }
  })

  function choose(row: RecordRow) {
    value = String(row[column] ?? '')
    selected = row
    open = false
    query = ''
  }
</script>

<div class="picker stack-label">
  <span>{label}{required ? ' *' : ''} <small class="hint-text">→ {entity}</small></span>
  <div class="picker-row">
    {#if open}
      <!-- svelte-ignore a11y_autofocus -->
      <input
        type="search"
        bind:value={query}
        placeholder={`Search ${entity} by ${display ?? column}`}
        aria-label={`Search ${entity} for ${label}`}
        autofocus
        onkeydown={(event) => {
          if (event.key === 'Escape') {
            event.stopPropagation()
            open = false
          }
          if (event.key === 'Enter') {
            event.preventDefault()
            if (options[0]) choose(options[0])
          }
        }}
      />
      <button class="ghost" type="button" onclick={() => (open = false)}>Done</button>
    {:else}
      <button class="ghost picker-value" type="button" aria-label={`Choose ${label}`} onclick={() => (open = true)}>
        {value ? (selected ? text(selected) : value) : 'None'}
      </button>
      {#if value && !required}
        <button class="ghost" type="button" aria-label={`Clear ${label}`} onclick={() => (value = '')}>Clear</button>
      {/if}
    {/if}
  </div>
  {#if open}
    <div class="options" role="listbox" aria-label={`${entity} records`}>
      {#if loading && options.length === 0}
        <p class="hint-text">Searching…</p>
      {:else if options.length === 0}
        <p class="hint-text">No matching records.</p>
      {:else}
        {#each options as row (String(row.id))}
          <button type="button" role="option" aria-selected={String(row[column]) === value} onclick={() => choose(row)}>
            {text(row)}
          </button>
        {/each}
      {/if}
    </div>
  {/if}
  {#if error}
    <p class="hint-text error-text">{error}</p>
  {/if}
</div>

<style>
  .picker-row {
    display: flex;
    gap: 0.4rem;
  }

  .picker-row input,
  .picker-value {
    flex: 1;
    min-width: 0;
  }

  .picker-value {
    display: block;
    text-align: left;
    background: var(--mb-bg);
    height: var(--mb-control-h);
    padding: 0 0.7rem;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .options {
    display: grid;
    max-height: 12rem;
    overflow: auto;
    border: 1px solid var(--mb-border);
    border-radius: 8px;
    background: var(--mb-bg);
    padding: 0.25rem;
  }

  .options button {
    border: 0;
    border-radius: 6px;
    background: transparent;
    color: var(--mb-fg);
    text-align: left;
    padding: 0.35rem 0.5rem;
    cursor: pointer;
  }

  .options button:hover,
  .options button[aria-selected='true'] {
    background: color-mix(in srgb, var(--mb-accent) 14%, transparent);
  }
</style>
