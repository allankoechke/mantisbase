<script lang="ts">
  import { apiPost, ApiError } from './api'
  import { navigate } from './router'
  import { bumpSchemas } from './schemas.svelte'
  import type { EntityType } from './types'

  let { onClose }: { onClose: () => void } = $props()

  let name = $state('')
  let type = $state<EntityType>('base')
  let fieldName = $state('title')
  let viewQuery = $state('SELECT id FROM posts')
  let error = $state('')
  let saving = $state(false)

  const nameOk = $derived(/^[A-Za-z0-9_]{1,64}$/.test(name))

  async function submit(event: Event) {
    event.preventDefault()
    error = ''
    if (!nameOk) {
      error = 'Use 1–64 letters, numbers, or underscores.'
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
        body.fields = fieldName.trim()
          ? [{ name: fieldName.trim(), type: 'string', required: type === 'base' }]
          : []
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

<div class="dialog-backdrop">
  <form class="dialog" onsubmit={submit}>
    <h2>New entity</h2>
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
      <label class="stack-label">
        First field
        <input bind:value={fieldName} placeholder="title" />
      </label>
    {/if}
    {#if error}
      <p class="error-text">{error}</p>
    {/if}
    <div class="dialog-actions">
      <button class="ghost" type="button" onclick={onClose}>Cancel</button>
      <button class="primary" type="submit" disabled={saving}>{saving ? 'Creating…' : 'Create entity'}</button>
    </div>
  </form>
</div>
