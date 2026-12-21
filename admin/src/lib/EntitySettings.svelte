<script lang="ts">
  import { apiDelete, apiGet, apiPatch, ApiError } from './api'
  import { hrefFor, navigate } from './router'
  import { bumpSchemas } from './schemas.svelte'
  import {
    FIELD_TYPES,
    INT_PRECISIONS,
    type AccessRule,
    type AuthFlags,
    type EntityRules,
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
  let rules = $state<Record<string, AccessRule>>({})
  let auth = $state<AuthFlags>({})
  let editingField = $state<SchemaField | null>(null)
  let pendingDelete = $state(false)

  const fields = $derived(schema?.fields ?? [])
  const constraintChange = $derived(required || unique || Boolean(fkEntity))
  const ruleNames = ['list', 'get', 'add', 'update', 'delete'] as const

  async function load() {
    error = ''
    const [record, list] = await Promise.all([
      apiGet<SchemaRecord>(`/api/v1/schemas/${encodeURIComponent(entity)}`),
      apiGet<SchemaRecord[]>('/api/v1/schemas'),
    ])
    schema = record.schema
    schemas = list
    const nextRules: Record<string, AccessRule> = {}
    for (const ruleName of ruleNames) {
      const current = record.schema.rules?.[ruleName] ?? { mode: '', expr: '' }
      nextRules[ruleName] = {
        mode: current.mode ?? '',
        expr: current.expr ?? '',
        entity: current.entity ?? '',
      }
    }
    rules = nextRules
    auth = { ...(record.schema.auth ?? {}) }
  }

  $effect(() => {
    entity
    void load().catch((err) => {
      error = err instanceof ApiError ? err.message : 'Could not load schema.'
    })
  })

  function startEdit(field: SchemaField) {
    editingField = field
    name = field.name
    type = field.type
    required = Boolean(field.required)
    unique = Boolean(field.unique)
    hidden = Boolean(field.hidden)
    writable = field.writable !== false
    multiple = Boolean(field.multiple)
    precision = field.precision || 'i32'
    validator = field.constraints?.validator ?? ''
    fkEntity = field.foreign_key?.entity ?? ''
    fkField = field.foreign_key?.field || 'id'
    fkOnDelete = field.foreign_key?.on_delete || 'RESTRICT'
  }

  function resetFieldForm() {
    editingField = null
    name = ''
    type = 'string'
    required = false
    unique = false
    hidden = false
    writable = true
    multiple = false
    precision = 'i32'
    validator = ''
    fkEntity = ''
    fkField = 'id'
    fkOnDelete = 'RESTRICT'
  }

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
      if (editingField) field.id = editingField.id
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
      notice = editingField ? `Updated field ${name}.` : `Added field ${name}.`
      resetFieldForm()
    } catch (err) {
      error = err instanceof ApiError ? err.message : editingField ? 'Could not update field.' : 'Could not add field.'
    } finally {
      saving = false
    }
  }

  async function deleteSchema() {
    saving = true
    error = ''
    try {
      await apiDelete(`/api/v1/schemas/${encodeURIComponent(entity)}`)
      bumpSchemas()
      navigate('/entities')
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not delete schema.'
    } finally {
      saving = false
      pendingDelete = false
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

  async function saveRules(event: Event) {
    event.preventDefault()
    saving = true
    error = ''
    notice = ''
    try {
      const payload: EntityRules = {}
      for (const ruleName of ruleNames) {
        payload[ruleName] = {
          mode: rules[ruleName]?.mode ?? '',
          expr: rules[ruleName]?.expr ?? '',
          entity: rules[ruleName]?.entity ?? '',
        }
      }
      const updated = await apiPatch<SchemaRecord>(`/api/v1/schemas/${encodeURIComponent(entity)}`, {
        rules: payload,
      })
      schema = updated.schema
      notice = 'Saved access rules.'
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not save rules.'
    } finally {
      saving = false
    }
  }

  async function saveAuth(event: Event) {
    event.preventDefault()
    saving = true
    error = ''
    notice = ''
    try {
      const updated = await apiPatch<SchemaRecord>(`/api/v1/schemas/${encodeURIComponent(entity)}`, { auth })
      schema = updated.schema
      notice = 'Saved auth methods.'
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not save auth methods.'
    } finally {
      saving = false
    }
  }

  function apiDocs(current: EntitySchema): string {
    const sample: Record<string, unknown> = {}
    for (const field of current.fields ?? []) {
      if (field.system || field.writable === false) continue
      sample[field.name] = field.type === 'bool' ? true : field.type === 'int' ? 1 : field.type === 'json' ? {} : 'value'
    }
    return [
      `GET /api/v1/entities/${current.name}?limit=50`,
      `GET /api/v1/entities/${current.name}/:id`,
      current.type === 'view' ? '# view entities are read-only' : `POST /api/v1/entities/${current.name}`,
      current.type === 'view' ? '' : JSON.stringify(sample, null, 2),
      current.type === 'view' ? '' : `PATCH /api/v1/entities/${current.name}/:id`,
      current.type === 'view' ? '' : `DELETE /api/v1/entities/${current.name}/:id`,
    ]
      .filter(Boolean)
      .join('\n')
  }
</script>

<section class="settings">
  <div class="toolbar">
    <a class="ghost" href={hrefFor(`/entities/${encodeURIComponent(entity)}`)}>Back to records</a>
    <button class="danger" type="button" onclick={() => (pendingDelete = true)}>Delete schema</button>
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
            <th class="row-actions"></th>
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
              <td class="row-actions">
                {#if !field.system}
                  <button class="primary" type="button" disabled={saving} onclick={() => startEdit(field)}>Edit</button>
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
        <h3>{editingField ? `Edit field ${editingField.name}` : 'Add field'}</h3>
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
          <label class="toggle-row">
            <span>Multiple files</span>
            <input class="switch" type="checkbox" bind:checked={multiple} />
          </label>
        {/if}
        <label class="toggle-row">
          <span>Required</span>
          <input class="switch" type="checkbox" bind:checked={required} />
        </label>
        <label class="toggle-row">
          <span>Unique</span>
          <input class="switch" type="checkbox" bind:checked={unique} />
        </label>
        <label class="toggle-row">
          <span>Hidden</span>
          <input class="switch" type="checkbox" bind:checked={hidden} />
        </label>
        <label class="toggle-row">
          <span>Writable</span>
          <input class="switch" type="checkbox" bind:checked={writable} />
        </label>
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
        <div class="dialog-actions">
          {#if editingField}
            <button class="ghost" type="button" onclick={resetFieldForm}>Cancel</button>
          {/if}
          <button class="primary" type="submit" disabled={saving}>
            {saving ? 'Saving…' : editingField ? 'Save field' : 'Add field'}
          </button>
        </div>
      </form>
    {:else}
      <div class="card pad">
        <h3>View query</h3>
        <pre>{schema.view_query}</pre>
        <p class="muted">View entities are read-only.</p>
      </div>
    {/if}

    <form class="card form-grid pad" onsubmit={saveRules}>
      <h3>Access rules</h3>
      <p class="muted">Custom expressions see the request (`auth`, `req.body`), not a stored row.</p>
      {#each ruleNames as ruleName (ruleName)}
        <div class="rule-row">
          <strong>{ruleName}</strong>
          <select bind:value={rules[ruleName].mode}>
            <option value="">admin only</option>
            <option value="public">public</option>
            <option value="auth">auth</option>
            <option value="custom">custom</option>
          </select>
          <input placeholder="auth entity filter" bind:value={rules[ruleName].entity} />
          <input placeholder="custom expression" bind:value={rules[ruleName].expr} />
        </div>
      {/each}
      <button class="primary" type="submit" disabled={saving}>Save rules</button>
    </form>

    {#if schema.type === 'auth'}
      <form class="card form-grid pad" onsubmit={saveAuth}>
        <h3>Auth methods</h3>
        <label class="toggle-row">
          <span>Password</span>
          <input class="switch" type="checkbox" bind:checked={auth.password} />
        </label>
        <label class="toggle-row">
          <span>OTP email codes</span>
          <input class="switch" type="checkbox" bind:checked={auth.otp} />
        </label>
        <label class="toggle-row">
          <span>OAuth</span>
          <input class="switch" type="checkbox" bind:checked={auth.oauth} />
        </label>
        <label class="toggle-row">
          <span>Require verified email</span>
          <input class="switch" type="checkbox" bind:checked={auth.requireEmailVerification} />
        </label>
        <p class="muted">OTP needs SMTP in Settings. Admins can edit `email_verified` on user records.</p>
        <button class="primary" type="submit" disabled={saving}>Save auth methods</button>
      </form>
    {/if}

    <div class="card pad">
      <h3>API</h3>
      <pre>{apiDocs(schema)}</pre>
    </div>
  {/if}

  {#if pendingDelete}
    <div class="dialog-backdrop">
      <div class="dialog">
        <h2>Delete schema {entity}?</h2>
        <p class="muted">This drops the table or view and cannot be undone.</p>
        <div class="dialog-actions">
          <button class="ghost" type="button" onclick={() => (pendingDelete = false)}>Cancel</button>
          <button class="danger" type="button" disabled={saving} onclick={deleteSchema}>Delete</button>
        </div>
      </div>
    </div>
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

  h3 {
    margin: 0;
  }

  a.ghost {
    text-decoration: none;
    display: inline-flex;
  }

  .rule-row {
    display: grid;
    grid-template-columns: 80px 140px 1fr 1fr;
    gap: 0.45rem;
    align-items: center;
  }

  pre {
    margin: 0;
    white-space: pre-wrap;
    font-family: var(--mb-mono);
    font-size: 0.85rem;
  }

  @media (max-width: 860px) {
    .rule-row {
      grid-template-columns: 1fr;
    }
  }
</style>
