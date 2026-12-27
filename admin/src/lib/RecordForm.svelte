<script lang="ts">
  import { isWritableField, type EntitySchema, type SchemaField } from './types'

  let {
    schema,
    record = null,
    submitLabel,
    onSubmit,
    onCancel,
  }: {
    schema: EntitySchema
    record?: Record<string, unknown> | null
    submitLabel: string
    onSubmit: (payload: { json: Record<string, unknown>; files: Record<string, File[]> }) => Promise<void>
    onCancel: () => void
  } = $props()

  const fields = $derived((schema.fields ?? []).filter((field) => isWritableField(field) || field.type === 'password' || field.type === 'secret'))
  const editing = $derived(Boolean(record))

  // Svelte stores a number (or null when empty) for inputs bound with type="number".
  let values = $state<Record<string, string | number | null>>({})
  let bools = $state<Record<string, boolean>>({})
  let files = $state<Record<string, File[]>>({})
  let error = $state('')
  let saving = $state(false)

  $effect(() => {
    schema.id
    record?.id
    const nextValues: Record<string, string> = {}
    const nextBools: Record<string, boolean> = {}
    for (const field of schema.fields ?? []) {
      if (!(isWritableField(field) || field.type === 'password' || field.type === 'secret')) continue
      const current = record?.[field.name]
      if (field.type === 'bool') {
        nextBools[field.name] = Boolean(current)
        continue
      }
      if (field.type === 'password' || field.type === 'secret') {
        nextValues[field.name] = record ? '********' : ''
        continue
      }
      if (current === null || current === undefined) {
        nextValues[field.name] = ''
        continue
      }
      nextValues[field.name] = typeof current === 'object' ? JSON.stringify(current, null, 2) : String(current)
    }
    values = nextValues
    bools = nextBools
    files = {}
    error = ''
  })

  function parseField(field: SchemaField): unknown {
    if (field.type === 'bool') return Boolean(bools[field.name])
    const raw = String(values[field.name] ?? '')
    if (field.type === 'password' || field.type === 'secret') {
      if (editing && (raw === '' || raw === '********')) return '********'
      return raw
    }
    if (raw.trim() === '') return field.required ? (field.type === 'int' || field.type === 'double' ? Number.NaN : '') : null
    if (field.type === 'int') return Number.parseInt(raw, 10)
    if (field.type === 'double') return Number.parseFloat(raw)
    if (field.type === 'json') return JSON.parse(raw)
    return raw
  }

  async function submit(event: Event) {
    event.preventDefault()
    error = ''
    saving = true
    try {
      const json: Record<string, unknown> = {}
      const upload: Record<string, File[]> = {}
      for (const field of fields) {
        if (field.type === 'file') {
          const chosen = files[field.name] ?? []
          if (chosen.length) upload[field.name] = chosen
          else if (!editing && field.required) throw new Error(`${field.name} is required.`)
          continue
        }
        if (field.writable === false) continue
        const value = parseField(field)
        if (typeof value === 'number' && Number.isNaN(value)) {
          throw new Error(`${field.name} must be a number.`)
        }
        if (!editing || value !== null || field.required) {
          if (value !== null || editing) json[field.name] = value
        }
      }
      await onSubmit({ json, files: upload })
    } catch (err) {
      error = err instanceof Error ? err.message : 'Could not save record.'
    } finally {
      saving = false
    }
  }

  function onFiles(field: SchemaField, event: Event) {
    const input = event.currentTarget as HTMLInputElement
    files = { ...files, [field.name]: Array.from(input.files ?? []) }
  }
</script>

<form class="form-grid" onsubmit={submit}>
  {#each fields as field (field.id)}
    {#if field.type === 'bool'}
      <label class="toggle-row">
        <span>{field.name}{field.required ? ' *' : ''}</span>
        <input class="switch" type="checkbox" bind:checked={bools[field.name]} />
      </label>
    {:else if field.type === 'file'}
      <label class="stack-label">
        {field.name}{field.required ? ' *' : ''}
        <input
          type="file"
          multiple={Boolean(field.multiple)}
          onchange={(event) => onFiles(field, event)}
        />
        {#if editing && record?.[field.name]}
          <span class="muted">
            Current: {Array.isArray(record[field.name]) ? (record[field.name] as unknown[]).join(', ') : String(record[field.name])}
            {#if field.multiple} — uploading again replaces the set with the files you choose.{/if}
          </span>
        {/if}
      </label>
    {:else if field.type === 'json'}
      <label class="stack-label">
        {field.name}{field.required ? ' *' : ''}
        <textarea rows="4" bind:value={values[field.name]}></textarea>
      </label>
    {:else}
      <label class="stack-label">
        {field.name}{field.required ? ' *' : ''}
        <input
          type={field.type === 'password' || field.type === 'secret'
            ? 'password'
            : field.type === 'int' || field.type === 'double'
              ? 'number'
              : 'text'}
          step={field.type === 'double' ? 'any' : undefined}
          bind:value={values[field.name]}
          required={Boolean(field.required) && !editing}
        />
      </label>
    {/if}
  {/each}

  {#if error}
    <p class="error-text">{error}</p>
  {/if}

  <div class="dialog-actions">
    <button class="ghost" type="button" onclick={onCancel}>Cancel</button>
    <button class="primary" type="submit" disabled={saving}>{saving ? 'Saving…' : submitLabel}</button>
  </div>
</form>

<style>
  textarea {
    resize: vertical;
    min-height: 6rem;
  }
</style>
