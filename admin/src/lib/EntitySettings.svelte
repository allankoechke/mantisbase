<script lang="ts">
  import { apiDelete, ApiError, errorMessage } from './api'
  import { confirmAction } from './confirm.svelte'
  import { apiDocs } from './apiDocs'
  import Drawer from './Drawer.svelte'
  import FieldEditor from './FieldEditor.svelte'
  import { draftFromField, emptyFieldDraft, fieldPayload, type FieldDraft } from './fieldDraft'
  import IconBtn from './IconBtn.svelte'
  import { hrefFor, navigate } from './router'
  import { bumpSchemas, loadSchema, loadSchemas, patchSchema } from './schemas.svelte'
  import {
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

  let fieldDraft = $state<FieldDraft>(emptyFieldDraft())
  let rules = $state<Record<string, AccessRule>>({})
  let auth = $state<AuthFlags>({})
  let editingField = $state<SchemaField | null>(null)
  let fieldFormOpen = $state(false)
  let pendingDelete = $state(false)
  let fieldError = $state('')

  const fields = $derived(schema?.fields ?? [])
  const ruleNames = ['list', 'get', 'add', 'update', 'delete'] as const

  async function load() {
    error = ''
    const [record, list] = await Promise.all([
      loadSchema(entity),
      loadSchemas(),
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
    fieldError = ''
    fieldFormOpen = true
    editingField = field
    fieldDraft = draftFromField(field)
  }

  function openAddField() {
    resetFieldForm()
    fieldFormOpen = true
  }

  function closeFieldForm() {
    resetFieldForm()
    fieldFormOpen = false
  }

  function resetFieldForm() {
    editingField = null
    fieldError = ''
    fieldDraft = emptyFieldDraft()
  }

  async function addField(event: Event) {
    event.preventDefault()
    if (!schema) return
    fieldError = ''
    notice = ''
    try {
      const field = fieldPayload(fieldDraft, editingField ?? undefined)
      if (!editingField && fields.some((item) => item.name === field.name)) {
        throw new Error(`Field ${field.name} already exists.`)
      }
      if (editingField && (editingField.name !== field.name || editingField.type !== field.type)) {
        const ok = await confirmAction(
          `Apply the rename or type change to ${editingField.name}? Existing clients may depend on the current column.`,
          { title: 'Change field?', confirmLabel: 'Apply', danger: false },
        )
        if (!ok) return
      }
      saving = true
      const updated = await patchSchema(entity, {
        fields: [field],
      })
      schema = updated.schema
      schemas = await loadSchemas()
      notice = editingField ? `Updated field ${fieldDraft.name}.` : `Added field ${fieldDraft.name}.`
      closeFieldForm()
    } catch (err) {
      fieldError = errorMessage(err, editingField ? 'Could not update field.' : 'Could not add field.')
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
      const updated = await patchSchema(entity, {
        fields: [{ id: field.id, op: 'delete' }],
      })
      schema = updated.schema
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
      const updated = await patchSchema(entity, {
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
      const updated = await patchSchema(entity, { auth })
      schema = updated.schema
      notice = 'Saved auth methods.'
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not save auth methods.'
    } finally {
      saving = false
    }
  }

</script>

<section class="settings">
  <div class="toolbar settings-toolbar">
    <IconBtn
      icon="back"
      label="Back to records"
      href={hrefFor(`/entities/${encodeURIComponent(entity)}`)}
    />
    {#if schema && schema.type !== 'view'}
      <button class="primary" type="button" onclick={openAddField}>+ Add field</button>
    {/if}
    <IconBtn icon="delete" label="Delete schema" tone="delete" onclick={() => (pendingDelete = true)} />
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
                  field.foreign_key ? `→ ${field.foreign_key.entity}.${field.foreign_key.field ?? 'id'}` : '',
                  field.protected ? 'protected' : '',
                  field.system ? 'system' : '',
                ]
                  .filter(Boolean)
                  .join(', ') || '—'}
              </td>
              <td class="row-actions">
                {#if !field.system}
                  <IconBtn icon="edit" label="Edit" tone="edit" disabled={saving} onclick={() => startEdit(field)} />
                  <IconBtn icon="delete" label="Delete" tone="delete" disabled={saving} onclick={() => removeField(field)} />
                {/if}
              </td>
            </tr>
          {/each}
        </tbody>
      </table>
    </div>

    {#if schema.type !== 'view'}
      <Drawer
        title={editingField ? `Edit field ${editingField.name}` : 'Add field'}
        open={fieldFormOpen}
        wide
        onClose={closeFieldForm}
      >
      <form class="form-grid" onsubmit={addField}>
        <FieldEditor bind:field={fieldDraft} {schemas} original={editingField} showSqliteHint />
        {#if fieldError}
          <p class="notice bad">{fieldError}</p>
        {/if}
        <div class="dialog-actions">
          <button class="ghost" type="button" onclick={closeFieldForm}>Cancel</button>
          <button class="primary" type="submit" disabled={saving}>
            {saving ? 'Saving…' : editingField ? 'Save field' : 'Add field'}
          </button>
        </div>
      </form>
      </Drawer>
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
    grid-template-columns: minmax(0, 1fr);
    gap: 0.9rem;
    min-width: 0;
  }

  .pad {
    padding: 1rem;
  }

  h3 {
    margin: 0;
  }

  .settings-toolbar {
    align-items: center;
  }

  .rule-row {
    display: grid;
    grid-template-columns: 80px 140px minmax(0, 1fr) minmax(0, 1fr);
    gap: 0.45rem;
    align-items: center;
    min-width: 0;
  }

  .rule-row select,
  .rule-row input {
    min-width: 0;
    width: 100%;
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
