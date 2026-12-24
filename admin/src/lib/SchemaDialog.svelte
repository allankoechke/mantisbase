<script lang="ts">
  import { apiGet, apiPost, ApiError } from './api'
  import Drawer from './Drawer.svelte'
  import FieldEditor from './FieldEditor.svelte'
  import { emptyFieldDraft, fieldPayload, type FieldDraft } from './fieldDraft'
  import { navigate } from './router'
  import { bumpSchemas } from './schemas.svelte'
  import type { EntityType, SchemaRecord } from './types'

  let { onClose }: { onClose: () => void } = $props()

  let name = $state('')
  let type = $state<EntityType>('base')
  let viewQuery = $state('SELECT id FROM posts')
  let fields = $state<FieldDraft[]>([emptyFieldDraft({ name: 'title', required: true })])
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
      {#each fields as field, index (field.key)}
        <div class="field-card">
          <div class="field-card-head">
            <span>{field.name.trim() || 'Untitled field'}</span>
            <button class="ghost" type="button" onclick={() => removeField(field.key)}>Remove</button>
          </div>
          <FieldEditor bind:field={fields[index]} {schemas} nameRequired={false} />
        </div>
      {/each}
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
