<script lang="ts">
  import { untrack } from 'svelte'
  import { apiGet, errorMessage } from './api'
  import FileInput from './FileInput.svelte'
  import { applyFileDraft, checkUpload, emptyFileDraft, fileNames, maxFiles, resultingCount, type FileDraft } from './files'
  import { entityPath, fromDateInput, toDateInput, type RecordRow } from './records'
  import RelationPicker from './RelationPicker.svelte'
  import {
    intRange,
    isNumberType,
    isTextType,
    isWritableField,
    validatorFor,
    type EntitySchema,
    type SchemaField,
  } from './types'

  let {
    schema,
    record = null,
    bulk = false,
    submitLabel,
    onSubmit,
    onCancel,
  }: {
    schema: EntitySchema
    record?: RecordRow | null
    bulk?: boolean
    submitLabel: string
    onSubmit: (payload: { json: Record<string, unknown>; files: Record<string, File[]> }) => Promise<void>
    onCancel: () => void
  } = $props()

  const fields = $derived(
    (schema.fields ?? []).filter((field) => isWritableField(field) && !(bulk && (field.type === 'file' || field.type === 'files'))),
  )
  const editing = $derived(Boolean(record) || bulk)
  let picked = $state<Record<string, boolean>>({})

  let values = $state<Record<string, string>>({})
  let initial: Record<string, string> = {}
  let files = $state<Record<string, FileDraft>>({})
  let revealed = $state<Record<string, boolean>>({})
  let cleared = $state<Record<string, boolean>>({})
  let error = $state('')
  let saving = $state(false)

  function isSensitive(field: SchemaField): boolean {
    return field.type === 'password' || field.type === 'secret' || field.name === 'password'
  }

  function isBigInt(field: SchemaField): boolean {
    return field.type === 'int' && (field.precision === 'i64' || field.precision === 'u64')
  }

  function toInput(field: SchemaField, value: unknown): string {
    if (value === null || value === undefined) return ''
    if (field.type === 'bool') return value ? 'true' : 'false'
    if (field.type === 'date') return toDateInput(value)
    if (field.type === 'json') return JSON.stringify(value, null, 2)
    return String(value)
  }

  function defaultOf(field: SchemaField): unknown {
    return field.constraints?.default_value ?? null
  }

  $effect.pre(() => {
    schema.id
    record?.id
    untrack(() => {
      const next: Record<string, string> = {}
      for (const field of fields) {
        if (isSensitive(field) || field.type === 'file') {
          next[field.name] = ''
        } else if (record) {
          next[field.name] = toInput(field, record[field.name])
        } else if (bulk) {
          next[field.name] = field.type === 'bool' && (field.required || field.name === 'email_verified') ? 'false' : ''
        } else {
          const fallback = defaultOf(field)
          next[field.name] = toInput(field, fallback ?? (field.type === 'bool' && field.required ? false : null))
        }
      }
      values = next
      initial = { ...next }
      files = Object.fromEntries(fields.filter((field) => field.type === 'file').map((field) => [field.name, emptyFileDraft()]))
      revealed = {}
      cleared = {}
      picked = {}
      error = ''
    })
  })

  function bound(value: unknown): number | null {
    return typeof value === 'number' ? value : null
  }

  function numberLimits(field: SchemaField): { min?: number; max?: number } {
    const min = bound(field.constraints?.min_value)
    const max = bound(field.constraints?.max_value)
    if (field.type === 'int') {
      const range = intRange(field.precision)
      return {
        min: Math.max(Number(range.min), min ?? -Infinity),
        max: Math.min(Number(range.max), max ?? Infinity),
      }
    }
    return { min: min ?? undefined, max: max ?? undefined }
  }

  function hint(field: SchemaField): string {
    const parts: string[] = []
    const min = bound(field.constraints?.min_value)
    const max = bound(field.constraints?.max_value)
    if (isTextType(field.type) && (min !== null || max !== null)) {
      parts.push(min !== null && max !== null ? `${min}–${max} characters.` : min !== null ? `At least ${min} characters.` : `At most ${max} characters.`)
    }
    if (isNumberType(field.type)) {
      const limits = numberLimits(field)
      if (isBigInt(field)) {
        const range = intRange(field.precision)
        parts.push(`Range ${min ?? range.min} to ${max ?? range.max}.`)
      } else if (limits.min !== undefined || limits.max !== undefined) {
        parts.push(`Range ${limits.min ?? '…'} to ${limits.max ?? '…'}.`)
      }
    }
    const validator = validatorFor(field.constraints?.validator)
    if (validator && (field.type === 'string' || field.type === 'password')) parts.push(validator.hint)
    if (field.type === 'date') parts.push('UTC.')
    if (editing && !bulk && field.hidden && !isSensitive(field)) parts.push('Hidden field. Leave blank to keep the stored value.')
    return parts.join(' ')
  }

  function unsafeInteger(field: SchemaField): boolean {
    if (!isBigInt(field)) return false
    const raw = (values[field.name] ?? '').trim()
    return /^[+-]?\d+$/.test(raw) && !Number.isSafeInteger(Number(raw))
  }

  function parseField(field: SchemaField): unknown {
    const raw = values[field.name] ?? ''
    if (raw.trim() === '') return null
    switch (field.type) {
      case 'bool':
        return raw === 'true'
      case 'int': {
        const text = raw.trim()
        if (!/^[+-]?\d+$/.test(text)) throw new Error(`${field.name} must be a whole number.`)
        const big = BigInt(text)
        const range = intRange(field.precision)
        if (big < range.min || big > range.max) {
          throw new Error(`${field.name} must be between ${range.min} and ${range.max}.`)
        }
        return Number(big)
      }
      case 'double': {
        const parsed = Number(raw)
        if (!Number.isFinite(parsed)) throw new Error(`${field.name} must be a number.`)
        return parsed
      }
      case 'json':
        try {
          return JSON.parse(raw)
        } catch {
          throw new Error(`${field.name} must be valid JSON.`)
        }
      case 'date':
        return fromDateInput(raw)
      default:
        return raw
    }
  }

  function checkConstraints(field: SchemaField, value: unknown) {
    const min = bound(field.constraints?.min_value)
    const max = bound(field.constraints?.max_value)
    if (typeof value === 'string' && isTextType(field.type)) {
      const length = new TextEncoder().encode(value).length
      if (min !== null && length < min) throw new Error(`${field.name} needs at least ${min} characters.`)
      if (max !== null && length > max) throw new Error(`${field.name} allows at most ${max} characters.`)
      const validator = validatorFor(field.constraints?.validator)
      if (validator && field.type !== 'secret' && !validator.pattern.test(value)) {
        throw new Error(`${field.name}: ${validator.hint}`)
      }
    }
    if (typeof value === 'number' && isNumberType(field.type)) {
      if (min !== null && value < min) throw new Error(`${field.name} must be at least ${min}.`)
      if (max !== null && value > max) throw new Error(`${field.name} must be at most ${max}.`)
    }
  }

  async function reveal(field: SchemaField) {
    if (!record) return
    error = ''
    try {
      const params = new URLSearchParams({ decrypt_secrets: '1', fields: field.name })
      const full = await apiGet<RecordRow>(`${entityPath(schema.name, record.id)}?${params}`)
      const secret = typeof full[field.name] === 'string' ? (full[field.name] as string) : ''
      initial[field.name] = secret
      values[field.name] = secret
      revealed[field.name] = true
    } catch (err) {
      error = errorMessage(err, 'Could not reveal the secret.')
    }
  }

  async function submit(event: Event) {
    event.preventDefault()
    error = ''
    saving = true
    try {
      const json: Record<string, unknown> = {}
      const upload: Record<string, File[]> = {}
      for (const field of fields) {
        const name = field.name
        if (bulk && !picked[name]) continue
        if (field.type === 'file') {
          const draft = files[name] ?? emptyFileDraft()
          const existing = fileNames(record?.[name])
          for (const file of draft.added) {
            const problem = checkUpload(field, file)
            if (problem) throw new Error(problem)
          }
          const count = resultingCount(existing, draft)
          if (count > maxFiles(field)) throw new Error(`${name} accepts at most ${maxFiles(field)} files.`)
          if (draft.replace && draft.added.length === 0) throw new Error(`Choose replacement files for ${name}.`)
          if (field.required && count === 0 && (!editing || existing.length > 0)) throw new Error(`${name} is required.`)
          applyFileDraft(field, existing, draft, json, upload)
          continue
        }
        if (cleared[name]) {
          if (bound(field.constraints?.min_value) !== null || bound(field.constraints?.max_value) !== null) {
            throw new Error(`${name} cannot be cleared because it has a minimum or maximum limit.`)
          }
          json[name] = null
          continue
        }
        const raw = values[name] ?? ''
        if (editing && !bulk && (raw === initial[name] || (field.type === 'date' && fromDateInput(raw) === fromDateInput(initial[name])))) {
          continue
        }
        const value = parseField(field)
        if (value === null) {
          if (field.required && (editing || defaultOf(field) === null)) throw new Error(`${name} is required.`)
          const constrained = bound(field.constraints?.min_value) !== null || bound(field.constraints?.max_value) !== null
          if (constrained && (editing || !isSensitive(field))) {
            throw new Error(`${name} needs a value because it has a minimum or maximum limit.`)
          }
          if (editing) json[name] = null
          continue
        }
        checkConstraints(field, value)
        json[name] = value
      }
      if (bulk && Object.keys(json).length === 0) throw new Error('Choose at least one field to change.')
      if (editing && Object.keys(json).length === 0 && Object.keys(upload).length === 0) {
        onCancel()
        return
      }
      await onSubmit({ json, files: upload })
    } catch (err) {
      error = errorMessage(err, 'Could not save record.')
    } finally {
      saving = false
    }
  }

  function setValue(field: SchemaField, event: Event) {
    values[field.name] = (event.currentTarget as HTMLInputElement).value
  }
</script>

{#snippet caption(field: SchemaField)}
  <span>{field.name}{field.required ? ' *' : ''}</span>
{/snippet}

{#snippet help(field: SchemaField)}
  {#if hint(field)}
    <span class="hint-text">{hint(field)}</span>
  {/if}
  {#if editing && !bulk && field.hidden && !field.required && !isSensitive(field)}
    <span>
      <button class="ghost small" type="button" onclick={() => (cleared[field.name] = !cleared[field.name])}>
        {cleared[field.name] ? 'Keep stored value' : 'Clear stored value'}
      </button>
    </span>
  {/if}
{/snippet}

<form class="form-grid" onsubmit={submit} novalidate>
  {#if fields.length === 0}
    <p class="hint-text">This entity has no writable fields.</p>
  {/if}
  {#each fields as field (field.id)}
    {#if bulk}
      <label class="check">
        <input type="checkbox" bind:checked={picked[field.name]} />
        Change {field.name}
      </label>
    {/if}
    {#if !bulk || picked[field.name]}
    {#if field.foreign_key}
      <RelationPicker
        entity={field.foreign_key.entity}
        column={field.foreign_key.field || 'id'}
        label={field.name}
        required={Boolean(field.required)}
        bind:value={values[field.name]}
      />
    {:else if field.type === 'bool'}
      {#if field.required || field.name === 'email_verified'}
        <label class="toggle-row">
          {@render caption(field)}
          <input
            class="switch"
            type="checkbox"
            checked={values[field.name] === 'true'}
            onchange={(event) => (values[field.name] = event.currentTarget.checked ? 'true' : 'false')}
          />
        </label>
      {:else}
        <label class="stack-label">
          {@render caption(field)}
          <select bind:value={values[field.name]}>
            <option value="">unset</option>
            <option value="true">true</option>
            <option value="false">false</option>
          </select>
          {@render help(field)}
        </label>
      {/if}
    {:else if field.type === 'file'}
      {#if files[field.name]}
        <FileInput {field} entity={schema.name} existing={fileNames(record?.[field.name])} bind:draft={files[field.name]} />
      {/if}
    {:else if field.type === 'json'}
      <label class="stack-label">
        {@render caption(field)}
        <textarea class="mono" rows="4" bind:value={values[field.name]}></textarea>
        {@render help(field)}
      </label>
    {:else if isSensitive(field)}
      <div class="stack-label">
        <label class="stack-label">
          {@render caption(field)}
          <input
            type={revealed[field.name] ? 'text' : 'password'}
            autocomplete="new-password"
            bind:value={values[field.name]}
            disabled={cleared[field.name]}
            placeholder={editing && !bulk ? (cleared[field.name] ? 'Will be cleared' : 'Unchanged') : ''}
          />
        </label>
        {#if editing && !bulk}
          <div class="inline-actions">
            {#if field.type === 'secret' && !field.hidden && record?.[field.name]}
              <button
                class="ghost small"
                type="button"
                onclick={() => (revealed[field.name] ? (revealed[field.name] = false) : reveal(field))}
              >
                {revealed[field.name] ? 'Hide' : 'Reveal'}
              </button>
            {/if}
            {#if !field.required && (field.hidden || record?.[field.name])}
              <button class="ghost small" type="button" onclick={() => (cleared[field.name] = !cleared[field.name])}>
                {cleared[field.name] ? 'Keep' : 'Clear'}
              </button>
            {/if}
          </div>
        {/if}
        {@render help(field)}
      </div>
    {:else if field.type === 'date'}
      <label class="stack-label">
        {@render caption(field)}
        <input type="datetime-local" step="1" value={values[field.name]} oninput={(event) => setValue(field, event)} />
        {@render help(field)}
      </label>
    {:else if isBigInt(field)}
      <label class="stack-label">
        {@render caption(field)}
        <input type="text" inputmode="numeric" class="mono" bind:value={values[field.name]} />
        {@render help(field)}
        {#if unsafeInteger(field)}
          <span class="notice">This value is beyond JavaScript's safe integer range and may lose precision.</span>
        {/if}
      </label>
    {:else if isNumberType(field.type)}
      <label class="stack-label">
        {@render caption(field)}
        <input
          type="number"
          step={field.type === 'double' ? 'any' : '1'}
          min={numberLimits(field).min}
          max={numberLimits(field).max}
          value={values[field.name]}
          oninput={(event) => setValue(field, event)}
        />
        {@render help(field)}
      </label>
    {:else}
      <label class="stack-label">
        {@render caption(field)}
        <input
          type={field.constraints?.validator === '@email' ? 'email' : 'text'}
          bind:value={values[field.name]}
          maxlength={bound(field.constraints?.max_value) ?? undefined}
        />
        {@render help(field)}
      </label>
    {/if}
    {/if}
  {/each}

  {#if error}
    <p class="notice bad">{error}</p>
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

  .inline-actions {
    display: flex;
    gap: 0.4rem;
  }

  .small {
    min-height: 0;
    padding: 0.2rem 0.55rem;
    font-size: 0.8rem;
  }
</style>
