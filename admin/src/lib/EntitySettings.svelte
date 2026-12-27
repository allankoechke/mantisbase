<script lang="ts">
  import { apiDelete, errorMessage } from './api'
  import { apiDocs } from './apiDocs'
  import AuthFlagsEditor from './AuthFlagsEditor.svelte'
  import { confirmAction } from './confirm.svelte'
  import CopyButton from './CopyButton.svelte'
  import Drawer from './Drawer.svelte'
  import EntityOAuth from './EntityOAuth.svelte'
  import FieldEditor from './FieldEditor.svelte'
  import { constraintsPayload, draftFromField, emptyFieldDraft, fieldPayload, type FieldDraft } from './fieldDraft'
  import IconBtn from './IconBtn.svelte'
  import IndexEditor from './IndexEditor.svelte'
  import { dropIndexColumn, indexDraft, indexesPayload, renameIndexColumn, type IndexDraft } from './indexes'
  import { hrefFor, navigate } from './router'
  import RuleEditor from './RuleEditor.svelte'
  import { ruleDraft, ruleNamesFor, rulePayload, sameRule, type RuleName } from './rules'
  import { bumpSchemas, loadSchema, loadSchemas, patchSchema, schemaState, settingsState } from './schemas.svelte'
  import {
    isValidName,
    type AccessRule,
    type AuthFlags,
    type EntityRules,
    type EntitySchema,
    type SchemaField,
  } from './types'

  let { entity, onClose }: { entity: string; onClose: () => void } = $props()

  let schema = $state<EntitySchema | null>(null)
  let error = $state('')
  let notice = $state('')
  let saving = $state(false)

  let fieldDraft = $state<FieldDraft>(emptyFieldDraft())
  let rules = $state<Partial<Record<RuleName, AccessRule>>>({})
  let auth = $state<AuthFlags>({})
  let editingField = $state<SchemaField | null>(null)
  let fieldFormOpen = $state(false)
  let fieldError = $state('')
  let newName = $state('')
  let hasApi = $state(true)
  let viewQuery = $state('')
  let indexes = $state<IndexDraft[]>([])
  let indexError = $state('')

  function indexesUsing(column: string) {
    return (schema?.indexes ?? []).filter((index) => index.columns.includes(column))
  }

  const fields = $derived(schema?.fields ?? [])
  const columnNames = $derived(fields.map((field) => field.name))
  const ruleNames = $derived(ruleNamesFor(schema?.type ?? 'base'))
  let invalidRules = $state<Partial<Record<RuleName, boolean>>>({})
  const rulesBlocked = $derived(
    ruleNames.some((ruleName) => {
      const rule = rules[ruleName]
      return invalidRules[ruleName] && rule && !sameRule(rule, schema?.rules?.[ruleName] ?? { mode: '' })
    }),
  )
  const locked = $derived(Boolean(settingsState.value?.disableSchemaMutations))
  const disabled = $derived(saving || locked)
  const constraintsOnly = $derived(Boolean(editingField?.system))

  function canEditConstraints(field: SchemaField): boolean {
    return schema?.type === 'auth' && Boolean(field.system) && ['name', 'email', 'password', 'avatar_url'].includes(field.name)
  }

  function apply(next: EntitySchema) {
    schema = next
    newName = next.name
    hasApi = next.has_api !== false
    viewQuery = next.view_query ?? ''
    const nextRules: Partial<Record<RuleName, AccessRule>> = {}
    for (const ruleName of ruleNamesFor(next.type)) nextRules[ruleName] = ruleDraft(next.rules?.[ruleName])
    rules = nextRules
    auth = { ...(next.auth ?? {}) }
    indexes = (next.indexes ?? []).map((index) => indexDraft(index))
  }

  async function load() {
    error = ''
    const [record] = await Promise.all([loadSchema(entity), loadSchemas()])
    apply(record.schema)
  }

  $effect(() => {
    entity
    void load().catch((err) => {
      error = errorMessage(err, 'Could not load schema.')
    })
  })

  $effect(() => {
    if (!notice) return
    const timer = setTimeout(() => (notice = ''), 4000)
    return () => clearTimeout(timer)
  })

  async function save(body: Record<string, unknown>, message: string): Promise<EntitySchema | null> {
    saving = true
    error = ''
    notice = ''
    try {
      const updated = await patchSchema(entity, body)
      schema = updated.schema
      notice = message
      return updated.schema
    } catch (err) {
      error = errorMessage(err, 'Could not save changes.')
      return null
    } finally {
      saving = false
    }
  }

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
      const field = editingField?.system
        ? { id: editingField.id, constraints: constraintsPayload(fieldDraft) }
        : fieldPayload(fieldDraft, editingField ?? undefined)
      if (!editingField && fields.some((item) => item.name === field.name)) {
        throw new Error(`Field ${field.name} already exists.`)
      }
      const body: Record<string, unknown> = { fields: [field] }
      const renamedFrom = editingField && !editingField.system && editingField.name !== field.name ? editingField.name : ''
      const affected = renamedFrom ? indexesUsing(renamedFrom) : []
      if (affected.length > 0) {
        body.indexes = renameIndexColumn(schema.indexes ?? [], renamedFrom, String(field.name))
      }
      if (editingField && !editingField.system && (editingField.name !== field.name || editingField.type !== field.type)) {
        const indexNote = affected.length
          ? ` Indexes ${affected.map((index) => index.name).join(', ')} will use the new name.`
          : ''
        const ok = await confirmAction(
          `Apply the rename or type change to ${editingField.name}? Existing clients may depend on the current column.${indexNote}`,
          { title: 'Change field?', confirmLabel: 'Apply', danger: false },
        )
        if (!ok) return
      }
      saving = true
      const updated = await patchSchema(entity, body)
      schema = updated.schema
      if (affected.length > 0) indexes = renameIndexColumn(indexes, renamedFrom, String(field.name))
      notice = editingField ? `Updated field ${fieldDraft.name}.` : `Added field ${fieldDraft.name}.`
      closeFieldForm()
    } catch (err) {
      fieldError = errorMessage(err, editingField ? 'Could not update field.' : 'Could not add field.')
    } finally {
      saving = false
    }
  }

  async function deleteSchema() {
    const ok = await confirmAction('This drops the table or view and cannot be undone.', {
      title: `Delete schema ${entity}?`,
      confirmLabel: 'Delete',
    })
    if (!ok) return
    saving = true
    error = ''
    try {
      await apiDelete(`/api/v1/schemas/${encodeURIComponent(entity)}`)
      bumpSchemas()
      navigate('/entities', true)
    } catch (err) {
      error = errorMessage(err, 'Could not delete schema.')
    } finally {
      saving = false
    }
  }

  async function removeField(field: SchemaField) {
    if (!schema || field.system) return
    const affected = indexesUsing(field.name)
    const indexNote = affected.length
      ? ` It is also removed from ${affected.map((index) => index.name).join(', ')}, and indexes left without columns are dropped.`
      : ''
    const ok = await confirmAction(`Every record loses its ${field.name} value.${indexNote} This cannot be undone.`, {
      title: `Delete field ${field.name}?`,
      confirmLabel: 'Delete',
    })
    if (!ok) return
    const body: Record<string, unknown> = { fields: [{ id: field.id, op: 'delete' }] }
    if (affected.length > 0) body.indexes = dropIndexColumn(schema.indexes ?? [], field.name)
    const updated = await save(body, `Deleted field ${field.name}.`)
    if (updated) indexes = dropIndexColumn(indexes, field.name)
  }

  async function saveIndexes(event: Event) {
    event.preventDefault()
    indexError = ''
    let payload
    try {
      payload = indexesPayload(indexes, columnNames)
    } catch (err) {
      indexError = errorMessage(err, 'Check the indexes.')
      return
    }
    saving = true
    notice = ''
    try {
      const updated = await patchSchema(entity, { indexes: payload })
      schema = updated.schema
      indexes = (updated.schema.indexes ?? []).map((index) => indexDraft(index))
      notice = 'Saved indexes.'
    } catch (err) {
      indexError = errorMessage(err, 'Could not save indexes.')
    } finally {
      saving = false
    }
  }

  async function saveGeneral(event: Event) {
    event.preventDefault()
    if (!schema) return
    const name = newName.trim()
    if (!isValidName(name)) {
      error = 'Entity names use 1–64 letters, numbers, or underscores.'
      return
    }
    const body: Record<string, unknown> = {}
    if (name !== schema.name) {
      const ok = await confirmAction(`API routes move from /entities/${schema.name} to /entities/${name}.`, {
        title: 'Rename entity?',
        confirmLabel: 'Rename',
        danger: false,
      })
      if (!ok) return
      body.name = name
    }
    if (hasApi !== (schema.has_api !== false)) body.has_api = hasApi
    if (Object.keys(body).length === 0) {
      notice = 'Nothing changed.'
      return
    }
    const updated = await save(body, 'Saved entity settings.')
    if (updated && updated.name !== entity) {
      navigate(`/entities/${encodeURIComponent(updated.name)}/settings`, true)
    }
  }

  async function saveView(event: Event) {
    event.preventDefault()
    const updated = await save({ view_query: viewQuery.trim() }, 'Saved view query.')
    if (updated) viewQuery = updated.view_query ?? ''
  }

  async function saveRules(event: Event) {
    event.preventDefault()
    if (rulesBlocked) return
    const payload: EntityRules = {}
    for (const ruleName of ruleNames) {
      const rule = rules[ruleName]
      if (rule) payload[ruleName] = rulePayload(rule)
    }
    const updated = await save({ rules: payload }, 'Saved access rules.')
    if (updated) {
      for (const ruleName of ruleNames) rules[ruleName] = ruleDraft(updated.rules?.[ruleName])
    }
  }

  async function saveAuth(event: Event) {
    event.preventDefault()
    await save({ auth }, 'Saved auth methods.')
  }
</script>

<Drawer title={`${entity} settings`} open xl onClose={() => !fieldFormOpen && onClose()}>
  <section class="settings">
    {#if locked}
      <p class="notice">
        Schema changes are turned off by the Disable schema mutations setting.
        <a class="link" href={hrefFor('/settings')}>Open settings</a>
      </p>
    {/if}
    {#if error}
      <p class="notice bad status" role="alert">{error}</p>
    {:else if notice}
      <p class="notice status" role="status">{notice}</p>
    {/if}

    {#if !schema && !error}
      <p class="muted">Loading entity settings…</p>
    {/if}

    {#if schema}
      <form class="card form-grid pad" onsubmit={saveGeneral}>
        <div class="field-card-head">
          <h3>Entity</h3>
          <IconBtn icon="delete" label="Delete schema" tone="delete" disabled={disabled} onclick={deleteSchema} />
        </div>
        <fieldset class="plain form-grid" disabled={locked}>
          <label class="stack-label">
            Name
            <input type="text" bind:value={newName} maxlength="64" required disabled={schema.type === 'view'} />
            {#if schema.type === 'view'}
              <span class="hint-text">Views cannot be renamed. Create a new view to use another name.</span>
            {/if}
          </label>
          <label class="toggle-row">
            <span>
              Expose REST API
              <small class="hint-text">(when off, record routes return 404 for everyone)</small>
            </span>
            <input class="switch" type="checkbox" bind:checked={hasApi} />
          </label>
          <div class="dialog-actions">
            <button class="primary" type="submit" disabled={disabled}>Save entity</button>
          </div>
        </fieldset>
      </form>

      {#if schema.type !== 'view'}
        <div class="fields">
          <div class="field-card-head">
            <h3>Fields</h3>
            <button class="primary" type="button" disabled={locked} onclick={openAddField}>+ Add field</button>
          </div>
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
                        <IconBtn icon="edit" label="Edit" tone="edit" disabled={disabled} onclick={() => startEdit(field)} />
                        <IconBtn icon="delete" label="Delete" tone="delete" disabled={disabled} onclick={() => removeField(field)} />
                      {:else if canEditConstraints(field)}
                        <IconBtn icon="edit" label="Edit constraints" tone="edit" disabled={disabled} onclick={() => startEdit(field)} />
                      {/if}
                    </td>
                  </tr>
                {/each}
              </tbody>
            </table>
          </div>
        </div>

        <form class="card form-grid pad" onsubmit={saveIndexes}>
          <h3>Indexes</h3>
          <fieldset class="plain form-grid" disabled={locked}>
            <IndexEditor bind:indexes columns={columnNames} entity={schema.name} />
            {#if indexError}
              <p class="notice bad">{indexError}</p>
            {/if}
            <div class="dialog-actions">
              <button class="primary" type="submit" disabled={disabled}>Save indexes</button>
            </div>
          </fieldset>
        </form>
      {:else}
        <form class="card form-grid pad" onsubmit={saveView}>
          <h3>View query</h3>
          <fieldset class="plain form-grid" disabled={locked}>
            <textarea class="mono" rows="6" bind:value={viewQuery} aria-label="View query" required></textarea>
            <p class="hint-text">A single SELECT statement that returns an id column. View records are read-only.</p>
            <div class="dialog-actions">
              <button class="primary" type="submit" disabled={disabled || !viewQuery.trim()}>Save query</button>
            </div>
          </fieldset>
        </form>
      {/if}

      <form class="card form-grid pad" onsubmit={saveRules}>
        <h3>Access rules</h3>
        <p class="hint-text">Admins always have access. Custom expressions see the request, not the stored row.</p>
        <fieldset class="plain form-grid" disabled={locked}>
          <div>
            {#each ruleNames as ruleName (ruleName)}
              {#if rules[ruleName]}
                <RuleEditor
                  name={ruleName}
                  bind:rule={rules[ruleName]!}
                  {fields}
                  onValidity={(invalid) => (invalidRules[ruleName] = invalid)}
                />
              {/if}
            {/each}
          </div>
          {#if rulesBlocked}
            <p class="hint-text error-text">Fix the expression errors before saving.</p>
          {/if}
          <div class="dialog-actions">
            <button class="primary" type="submit" disabled={disabled || rulesBlocked}>Save rules</button>
          </div>
        </fieldset>
      </form>

      {#if schema.type === 'auth'}
        <form class="card form-grid pad" onsubmit={saveAuth}>
          <h3>Auth methods</h3>
          <fieldset class="plain form-grid" disabled={locked}>
            <AuthFlagsEditor bind:auth />
            <p class="hint-text">OTP needs SMTP in Settings. Admins can edit email_verified on user records.</p>
            <div class="dialog-actions">
              <button class="primary" type="submit" disabled={disabled}>Save auth methods</button>
            </div>
          </fieldset>
        </form>
        <div class="card form-grid pad">
          <h3>OAuth providers</h3>
          <EntityOAuth {schema} />
          <a class="link" href={hrefFor('/settings/oauth')}>Manage OAuth providers</a>
        </div>
      {/if}

      <div class="card pad form-grid">
        <div class="field-card-head">
          <h3>API</h3>
          <CopyButton value={apiDocs(schema)} label="Copy docs" />
        </div>
        <pre>{apiDocs(schema)}</pre>
      </div>
    {/if}
  </section>
</Drawer>

<Drawer title={editingField ? `Edit field ${editingField.name}` : 'Add field'} open={fieldFormOpen} wide onClose={closeFieldForm}>
  <form class="form-grid" onsubmit={addField}>
    {#if constraintsOnly}
      <p class="hint-text">System auth fields only allow constraint changes.</p>
    {/if}
    <FieldEditor bind:field={fieldDraft} schemas={schemaState.items} original={editingField} {constraintsOnly} showSqliteHint />
    {#if fieldError}
      <p class="notice bad">{fieldError}</p>
    {/if}
    <div class="dialog-actions">
      <button class="ghost" type="button" onclick={closeFieldForm}>Cancel</button>
      <button class="primary" type="submit" disabled={disabled}>
        {saving ? 'Saving…' : editingField ? 'Save field' : 'Add field'}
      </button>
    </div>
  </form>
</Drawer>

<style>
  .settings {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.9rem;
    min-width: 0;
  }

  .fields {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.6rem;
  }

  .fields h3 {
    margin: 0;
  }

  .status {
    position: sticky;
    top: 0;
    z-index: 2;
    box-shadow: var(--mb-shadow);
  }

  pre {
    margin: 0;
    white-space: pre-wrap;
    font-family: var(--mb-mono);
    font-size: 0.85rem;
  }
</style>
