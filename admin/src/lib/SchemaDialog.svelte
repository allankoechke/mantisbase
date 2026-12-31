<script lang="ts">
  import { apiPost, errorMessage } from './api'
  import Drawer from './Drawer.svelte'
  import FieldEditor from './FieldEditor.svelte'
  import { changeFieldType, emptyFieldDraft, fieldPayload, hasCustomOptions, type FieldDraft } from './fieldDraft'
  import IconBtn from './IconBtn.svelte'
  import { navigate } from './router'
  import { bumpSchemas, loadSchemas } from './schemas.svelte'
  import AuthFlagsEditor from './AuthFlagsEditor.svelte'
  import IndexEditor from './IndexEditor.svelte'
  import { dropIndexColumn, indexesPayload, renameIndexColumn, type IndexDraft } from './indexes'
  import RuleEditor from './RuleEditor.svelte'
  import { ruleDraft, ruleNamesFor, rulePayload, type RuleName } from './rules'
  import {
    FIELD_TYPES,
    isValidName,
    systemFieldsFor,
    type AccessRule,
    type AuthFlags,
    type EntityRules,
    type EntityType,
    type SchemaRecord,
  } from './types'

  let { onClose }: { onClose: () => void } = $props()

  let name = $state('')
  let type = $state<EntityType>('base')
  let viewQuery = $state('SELECT id FROM posts')
  let fields = $state<FieldDraft[]>([emptyFieldDraft({ name: 'title', required: true })])
  let openOptions = $state<string[]>([])
  let schemas = $state<SchemaRecord[]>([])
  let error = $state('')
  let saving = $state(false)
  let hasApi = $state(true)
  let auth = $state<AuthFlags>({ password: true, otp: false, oauth: false, requireEmailVerification: false })
  let rules = $state<Record<RuleName, AccessRule>>({
    list: ruleDraft(),
    get: ruleDraft(),
    add: ruleDraft(),
    update: ruleDraft(),
    delete: ruleDraft(),
  })
  const ruleNames = $derived(ruleNamesFor(type))
  let invalidRules = $state<Partial<Record<RuleName, boolean>>>({})
  const rulesBlocked = $derived(ruleNames.some((ruleName) => invalidRules[ruleName]))
  let indexes = $state<IndexDraft[]>([])

  const nameOk = $derived(isValidName(name))
  const selfFields = $derived([
    ...systemFieldsFor(type),
    ...fields.filter((field) => isValidName(field.name.trim())).map((field) => ({ name: field.name.trim(), type: field.type })),
  ])
  const indexColumns = $derived([...new Set(selfFields.map((field) => field.name))])

  $effect(() => {
    void loadSchemas()
      .then((list) => {
        schemas = list
      })
      .catch(() => {
        schemas = []
      })
  })

  function addField() {
    fields = [...fields, emptyFieldDraft()]
  }

  function removeField(key: string) {
    const removed = fields.find((field) => field.key === key)?.name.trim() || lastNames.get(key)
    lastNames.delete(key)
    if (removed && indexes.some((index) => index.columns.includes(removed))) {
      indexes = dropIndexColumn(indexes, removed)
    }
    fields = fields.filter((field) => field.key !== key)
    openOptions = openOptions.filter((item) => item !== key)
  }

  const lastNames = new Map<string, string>()

  function renameField(field: FieldDraft, value: string) {
    const before = field.name.trim() || lastNames.get(field.key) || ''
    const after = value.trim()
    field.name = value
    if (!after) {
      lastNames.set(field.key, before)
      return
    }
    lastNames.delete(field.key)
    if (before && before !== after && indexes.some((index) => index.columns.includes(before))) {
      indexes = renameIndexColumn(indexes, before, after)
    }
  }

  function fieldLabel(field: FieldDraft, index: number) {
    return field.name.trim() || `field ${index + 1}`
  }

  function toggleOptions(key: string) {
    openOptions = openOptions.includes(key) ? openOptions.filter((item) => item !== key) : [...openOptions, key]
  }

  async function submit(event: Event) {
    event.preventDefault()
    error = ''
    if (rulesBlocked) return
    if (!nameOk) {
      error = 'Use 1–64 letters, numbers, or underscores.'
      return
    }
    const namedFields = fields.filter((field) => field.name.trim())
    if (type !== 'view' && namedFields.length === 0 && type === 'base') {
      error = 'Add at least one field.'
      return
    }
    const seen = new Set<string>()
    for (const field of namedFields) {
      const fieldName = field.name.trim()
      if (seen.has(fieldName)) {
        error = `Field ${fieldName} is listed more than once.`
        return
      }
      seen.add(fieldName)
    }
    saving = true
    try {
      const ruleBody: EntityRules = {}
      for (const ruleName of ruleNames) ruleBody[ruleName] = rulePayload(rules[ruleName])
      const body: Record<string, unknown> = { name, type, has_api: hasApi, rules: ruleBody }
      if (type === 'view') {
        body.view_query = viewQuery
      } else {
        body.fields = namedFields.map((field) => fieldPayload(field, undefined, name))
        if (indexes.length > 0) body.indexes = indexesPayload(indexes, indexColumns)
        if (type === 'auth') body.auth = auth
      }
      await apiPost('/api/v1/schemas', body)
      bumpSchemas()
      onClose()
      navigate(`/entities/${encodeURIComponent(name)}`)
    } catch (err) {
      error = errorMessage(err, 'Could not create schema.')
    } finally {
      saving = false
    }
  }
</script>

<Drawer title="New entity" open xl onClose={onClose}>
  <form class="form-grid" onsubmit={submit}>
    <label class="stack-label">
      Name
      <input type="text" bind:value={name} required maxlength="64" placeholder="posts" />
    </label>
    <label class="stack-label">
      Type
      <select bind:value={type}>
        <option value="base">base</option>
        <option value="auth">auth</option>
        <option value="view">view</option>
      </select>
    </label>
    {#if type === 'view'}
      <label class="stack-label">
        View query
        <textarea rows="4" bind:value={viewQuery}></textarea>
      </label>
    {:else}
      <div class="field-card-head">
        <strong>Fields</strong>
        <button class="ghost" type="button" onclick={addField}>+ Add field</button>
      </div>
      {#if type === 'auth'}
        <p class="muted">Auth entities already include email, password, and related system fields.</p>
      {/if}
      <div class="field-rows">
        {#each fields as field, index (field.key)}
          <div class={['field-row-wrap', openOptions.includes(field.key) && 'open']}>
            <div class="field-row">
              <input
                type="text"
                value={field.name}
                oninput={(event) => renameField(fields[index], event.currentTarget.value)}
                placeholder="field_name"
                maxlength="64"
                aria-label={`Field ${index + 1} name`}
                aria-invalid={field.name.trim() !== '' && !isValidName(field.name.trim())}
              />
              <select
                value={field.type}
                onchange={(event) => changeFieldType(fields[index], event.currentTarget.value)}
                aria-label={`Field ${index + 1} type`}
              >
                {#each FIELD_TYPES as item (item)}
                  <option value={item}>{item}</option>
                {/each}
              </select>
              <IconBtn
                icon="settings"
                label={`${openOptions.includes(field.key) ? 'Hide' : 'Show'} options for ${fieldLabel(field, index)}`}
                tone={hasCustomOptions(field) || openOptions.includes(field.key) ? 'accent' : 'neutral'}
                onclick={() => toggleOptions(field.key)}
              />
              <IconBtn icon="delete" label={`Remove ${fieldLabel(field, index)}`} tone="delete" onclick={() => removeField(field.key)} />
            </div>
            {#if field.name.trim() !== '' && !isValidName(field.name.trim())}
              <p class="error-text hint-text">Field names use letters, numbers, and underscores.</p>
            {/if}
            {#if openOptions.includes(field.key)}
              <div class="field-options">
                <FieldEditor bind:field={fields[index]} {schemas} {selfFields} selfName={name} optionsOnly />
              </div>
            {/if}
          </div>
        {/each}
      </div>
      <details class="section-toggle">
        <summary>Indexes{indexes.length ? ` · ${indexes.length}` : ''}</summary>
        <IndexEditor bind:indexes columns={indexColumns} entity={name} />
      </details>
    {/if}
    <details class="section-toggle">
      <summary>API access{hasApi ? '' : ' · off'}</summary>
      <label class="toggle-row">
        <span>Expose REST API</span>
        <input class="switch" type="checkbox" bind:checked={hasApi} />
      </label>
      <p class="hint-text">Turn this off for internal tables. Record routes then return 404 for everyone.</p>
    </details>
    {#if type === 'auth'}
      <details class="section-toggle">
        <summary>Auth methods</summary>
        <AuthFlagsEditor bind:auth />
      </details>
    {/if}
    <details class="section-toggle">
      <summary>Access rules</summary>
      <div>
        {#each ruleNames as ruleName (ruleName)}
          <RuleEditor
            name={ruleName}
            bind:rule={rules[ruleName]}
            extraEntities={type === 'auth' && nameOk ? [name] : []}
            fields={type === 'view' ? [] : selfFields}
            onValidity={(invalid) => (invalidRules[ruleName] = invalid)}
          />
        {/each}
      </div>
    </details>
    {#if rulesBlocked}
      <p class="hint-text error-text">Fix the access rule expression errors before creating this entity.</p>
    {/if}
    {#if error}
      <p class="notice bad">{error}</p>
    {/if}
    <div class="dialog-actions">
      <button class="ghost" type="button" onclick={onClose}>Cancel</button>
      <button class="primary" type="submit" disabled={saving || rulesBlocked}>{saving ? 'Creating…' : 'Create entity'}</button>
    </div>
  </form>
</Drawer>

<style>
  .field-rows {
    display: grid;
    gap: 0.5rem;
  }

  .field-row-wrap {
    display: grid;
    gap: 0.6rem;
    border: 1px solid transparent;
    border-radius: 10px;
  }

  .field-row-wrap.open {
    border-color: var(--mb-border);
    background: var(--mb-bg);
    padding: 0.6rem;
  }

  .field-row {
    display: grid;
    grid-template-columns: minmax(0, 1fr) minmax(6.5rem, 9rem) auto auto;
    align-items: center;
    gap: 0.45rem;
  }

  .field-row input,
  .field-row select {
    width: 100%;
    min-width: 0;
  }

  .field-row input[aria-invalid='true'] {
    border-color: var(--mb-danger);
  }

  .field-options {
    border-top: 1px solid var(--mb-border);
    padding-top: 0.7rem;
  }
</style>
