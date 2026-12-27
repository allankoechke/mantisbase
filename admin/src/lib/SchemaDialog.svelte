<script lang="ts">
  import { apiGet, apiPost, ApiError } from './api'
  import Drawer from './Drawer.svelte'
  import FieldEditor from './FieldEditor.svelte'
  import { emptyFieldDraft, fieldPayload, hasCustomOptions, type FieldDraft } from './fieldDraft'
  import IconBtn from './IconBtn.svelte'
  import { navigate } from './router'
  import { bumpSchemas } from './schemas.svelte'
  import { FIELD_TYPES, type EntityType, type SchemaRecord } from './types'

  let { onClose }: { onClose: () => void } = $props()

  let name = $state('')
  let type = $state<EntityType>('base')
  let viewQuery = $state('SELECT id FROM posts')
  let fields = $state<FieldDraft[]>([emptyFieldDraft({ name: 'title', required: true })])
  let openOptions = $state<string[]>([])
  let schemas = $state<SchemaRecord[]>([])
  let error = $state('')
  let saving = $state(false)

  const nameOk = $derived(/^[A-Za-z0-9_]{1,64}$/.test(name))

  $effect(() => {
    void apiGet<SchemaRecord[]>('/api/v1/schemas')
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
    fields = fields.filter((field) => field.key !== key)
    openOptions = openOptions.filter((item) => item !== key)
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
    if (!nameOk) {
      error = 'Use 1–64 letters, numbers, or underscores.'
      return
    }
    const namedFields = fields.filter((field) => field.name.trim())
    if (type !== 'view' && namedFields.length === 0 && type === 'base') {
      error = 'Add at least one field.'
      return
    }
    saving = true
    try {
      const body: Record<string, unknown> = { name, type }
      if (type === 'view') {
        body.view_query = viewQuery
        body.rules = {
          list: { mode: 'public', expr: '' },
          get: { mode: 'public', expr: '' },
        }
      } else {
        body.fields = namedFields.map((field) => fieldPayload(field))
        body.rules = {
          list: { mode: '', expr: '' },
          get: { mode: '', expr: '' },
          add: { mode: '', expr: '' },
          update: { mode: '', expr: '' },
          delete: { mode: '', expr: '' },
        }
        if (type === 'auth') {
          body.auth = { password: true, otp: false, oauth: false, requireEmailVerification: false }
        }
      }
      await apiPost('/api/v1/schemas', body)
      bumpSchemas()
      onClose()
      navigate(`/entities/${encodeURIComponent(name)}`)
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not create schema.'
    } finally {
      saving = false
    }
  }
</script>

<Drawer title="New entity" open xl onClose={onClose}>
  <form class="form-grid" onsubmit={submit}>
    <label class="stack-label">
      Name
      <input bind:value={name} required maxlength="64" placeholder="posts" />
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
                bind:value={fields[index].name}
                placeholder="field_name"
                aria-label={`Field ${index + 1} name`}
              />
              <select bind:value={fields[index].type} aria-label={`Field ${index + 1} type`}>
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
            {#if openOptions.includes(field.key)}
              <div class="field-options">
                <FieldEditor bind:field={fields[index]} {schemas} optionsOnly />
              </div>
            {/if}
          </div>
        {/each}
      </div>
    {/if}
    {#if error}
      <p class="error-text">{error}</p>
    {/if}
    <div class="dialog-actions">
      <button class="ghost" type="button" onclick={onClose}>Cancel</button>
      <button class="primary" type="submit" disabled={saving}>{saving ? 'Creating…' : 'Create entity'}</button>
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

  .field-options {
    border-top: 1px solid var(--mb-border);
    padding-top: 0.7rem;
  }
</style>
