<script lang="ts">
  import { apiGet, apiPatch, ApiError } from './api'
  import { hrefFor } from './router'
  import { bumpSchemas } from './schemas.svelte'
  import {
    FIELD_TYPES,
    INT_PRECISIONS,
    type EntitySchema,
    type SchemaField,
    type SchemaRecord,
  } from './types'

  let { entity }: { entity: string } = $props()

  let schema = $state<EntitySchema | null>(null)
  let schemas = $state<SchemaRecord[]>([])
  let error = $state('')
  let notice = $state('')
  let saving = $state(false)

  let name = $state('')
  let type = $state('string')
  let required = $state(false)
  let unique = $state(false)
  let hidden = $state(false)
  let writable = $state(true)
  let multiple = $state(false)
  let precision = $state('i32')
  let validator = $state('')
  let fkEntity = $state('')
  let fkField = $state('id')
  let fkOnDelete = $state('RESTRICT')

  const fields = $derived(schema?.fields ?? [])
  const constraintChange = $derived(required || unique || Boolean(fkEntity))

  async function load() {
    error = ''
    const [record, list] = await Promise.all([
      apiGet<SchemaRecord>(`/api/v1/schemas/${encodeURIComponent(entity)}`),
      apiGet<SchemaRecord[]>('/api/v1/schemas'),
    ])
    schema = record.schema
    schemas = list
  }

  $effect(() => {
    entity
    void load().catch((err) => {
      error = err instanceof ApiError ? err.message : 'Could not load schema.'
    })
  })

  async function addField(event: Event) {
    event.preventDefault()
    if (!schema) return
    saving = true
    error = ''
    notice = ''
    try {
      const field: Record<string, unknown> = {
        name,
        type,
        required,
        unique,
        hidden,
        writable,
      }
      if (type === 'int') field.precision = precision
      if (type === 'file') field.multiple = multiple
      if (validator) field.constraints = { validator }
      if (fkEntity) {
        field.foreign_key = { entity: fkEntity, field: fkField || 'id', on_delete: fkOnDelete }
      }
      const updated = await apiPatch<SchemaRecord>(`/api/v1/schemas/${encodeURIComponent(entity)}`, {
        fields: [field],
      })
      schema = updated.schema
      bumpSchemas()
      notice = `Added field ${name}.`
      name = ''
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not add field.'
    } finally {
      saving = false
    }
  }

  async function removeField(field: SchemaField) {
    if (!schema || field.system) return
    saving = true
    error = ''
    try {
      const updated = await apiPatch<SchemaRecord>(`/api/v1/schemas/${encodeURIComponent(entity)}`, {
        fields: [{ id: field.id, op: 'delete' }],
      })
      schema = updated.schema
      bumpSchemas()
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not delete field.'
    } finally {
      saving = false
    }
  }
</script>

<section class="settings">
  <div class="toolbar">
    <a class="ghost" href={hrefFor(`/entities/${encodeURIComponent(entity)}`)}>Back to records</a>
  </div>

  {#if error}
    <p class="error-text">{error}</p>
  {/if}
  {#if notice}
    <p class="muted">{notice}</p>
  {/if}

  {#if schema}
    <div class="table-card">
      <table>
        <thead>
          <tr>
            <th>Name</th>
            <th>Type</th>
            <th>Flags</th>
            <th></th>
          </tr>
        </thead>
        <tbody>
          {#each fields as field (field.id)}
            <tr>
              <td>{field.name}</td>
              <td>{field.type}{field.precision ? ` · ${field.precision}` : ''}</td>
              <td>
                {[
                  field.required ? 'required' : '',
                  field.unique ? 'unique' : '',
                  field.hidden ? 'hidden' : '',
                  field.writable === false ? 'read-only' : '',
                  field.system ? 'system' : '',
                ]
                  .filter(Boolean)
                  .join(', ') || '—'}
              </td>
              <td>
                {#if !field.system}
                  <button class="danger" type="button" disabled={saving} onclick={() => removeField(field)}>Delete</button>
                {/if}
              </td>
            </tr>
          {/each}
        </tbody>
      </table>
    </div>

    {#if schema.type !== 'view'}
      <form class="card form-grid pad" onsubmit={addField}>
        <h3>Add field</h3>
        <label class="stack-label">Name <input bind:value={name} required /></label>
        <label class="stack-label">
          Type
          <select bind:value={type}>
            {#each FIELD_TYPES as item (item)}
              <option value={item}>{item}</option>
            {/each}
          </select>
        </label>
        {#if type === 'int'}
          <label class="stack-label">
            Precision
            <select bind:value={precision}>
              {#each INT_PRECISIONS as item (item)}
                <option value={item}>{item}</option>
              {/each}
            </select>
          </label>
        {/if}
        {#if type === 'file'}
          <label class="check"><input type="checkbox" bind:checked={multiple} /> multiple</label>
        {/if}
        <label class="check"><input type="checkbox" bind:checked={required} /> required</label>
        <label class="check"><input type="checkbox" bind:checked={unique} /> unique</label>
        <label class="check"><input type="checkbox" bind:checked={hidden} /> hidden</label>
        <label class="check"><input type="checkbox" bind:checked={writable} /> writable</label>
        <label class="stack-label">
          Validator
          <select bind:value={validator}>
            <option value="">none</option>
            <option value="@email">@email</option>
            <option value="@password">@password</option>
            <option value="@password-long">@password-long</option>
          </select>
        </label>
        <label class="stack-label">
          Foreign key entity
          <select bind:value={fkEntity}>
            <option value="">none</option>
            {#each schemas as item (item.id)}
              <option value={item.schema.name}>{item.schema.name}</option>
            {/each}
          </select>
        </label>
        {#if fkEntity}
          <label class="stack-label">FK field <input bind:value={fkField} /></label>
          <label class="stack-label">
            On delete
            <select bind:value={fkOnDelete}>
              <option>RESTRICT</option>
              <option>CASCADE</option>
              <option>SET NULL</option>
            </select>
          </label>
        {/if}
        {#if constraintChange}
          <p class="muted">On SQLite, required/unique/FK changes rebuild the table and return 400 if existing rows cannot satisfy the change.</p>
        {/if}
        <button class="primary" type="submit" disabled={saving}>{saving ? 'Saving…' : 'Add field'}</button>
      </form>
    {/if}
  {/if}
</section>

<style>
  .settings {
    display: grid;
    gap: 0.9rem;
  }

  .pad {
    padding: 1rem;
  }

  .check {
    display: flex;
    align-items: center;
    gap: 0.45rem;
  }

  h3 {
    margin: 0;
  }

  a.ghost {
    text-decoration: none;
    display: inline-flex;
  }
</style>
