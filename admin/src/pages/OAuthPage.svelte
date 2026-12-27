<script lang="ts">
  import { apiDelete, apiGet, apiPatch, apiPost, ApiError } from '../lib/api'
  import Drawer from '../lib/Drawer.svelte'
  import IconBtn from '../lib/IconBtn.svelte'
  import { loadSchemas } from '../lib/schemas.svelte'
  import type { SchemaRecord } from '../lib/types'

  type Provider = {
    id: string
    name: string
    client_id: string
    enabled: boolean
    is_preset: boolean
    scopes?: string
  }

  type EntityProvider = {
    id: string
    name: string
    enabled_for_entity: boolean
  }

  let providers = $state<Provider[]>([])
  let schemas = $state<SchemaRecord[]>([])
  let entityName = $state('')
  let entityProviders = $state<EntityProvider[]>([])
  let error = $state('')
  let notice = $state('')
  let entityNotice = $state('')
  let name = $state('')
  let clientId = $state('')
  let clientSecret = $state('')
  let editing = $state<Provider | null>(null)
  let formOpen = $state(false)

  const authEntities = $derived(schemas.filter((item) => item.schema.type === 'auth'))

  async function load() {
    error = ''
    providers = await apiGet<Provider[]>('/api/v1/sys/oauth/providers')
    schemas = await loadSchemas()
    if (!entityName) entityName = authEntities[0]?.schema.name ?? ''
    await loadEntityProviders()
  }

  async function loadEntityProviders() {
    entityNotice = ''
    if (!entityName) {
      entityProviders = []
      return
    }
    try {
      entityProviders = await apiGet<EntityProvider[]>(
        `/api/v1/auth/${encodeURIComponent(entityName)}/oauth/providers`,
      )
    } catch (err) {
      entityProviders = providers
        .filter((provider) => provider.enabled)
        .map((provider) => ({ id: provider.id, name: provider.name, enabled_for_entity: false }))
      entityNotice =
        err instanceof ApiError
          ? `${err.message} Enable OAuth on the entity settings page, then toggle providers here.`
          : 'Could not load entity OAuth providers.'
    }
  }

  $effect(() => {
    void load().catch((err) => {
      error = err instanceof ApiError ? err.message : 'Could not load OAuth providers.'
    })
  })

  $effect(() => {
    entityName
    if (!entityName) return
    void loadEntityProviders().catch((err) => {
      error = err instanceof ApiError ? err.message : 'Could not load entity providers.'
    })
  })

  function closeForm() {
    formOpen = false
    editing = null
    name = ''
    clientId = ''
    clientSecret = ''
  }

  function openCreate() {
    editing = null
    name = ''
    clientId = ''
    clientSecret = ''
    formOpen = true
  }

  async function saveProvider(event: Event) {
    event.preventDefault()
    error = ''
    notice = ''
    try {
      if (editing) {
        const body: Record<string, string | boolean> = { client_id: clientId, enabled: editing.enabled }
        if (clientSecret) body.client_secret = clientSecret
        await apiPatch(`/api/v1/sys/oauth/providers/${encodeURIComponent(editing.id)}`, body)
        notice = 'Provider updated.'
      } else {
        await apiPost('/api/v1/sys/oauth/providers', {
          name,
          client_id: clientId,
          client_secret: clientSecret,
        })
        notice = 'Provider added.'
      }
      closeForm()
      await load()
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not save provider.'
    }
  }

  function startEdit(provider: Provider) {
    editing = provider
    name = provider.name
    clientId = provider.client_id
    clientSecret = ''
    formOpen = true
  }

  async function removeProvider(provider: Provider) {
    try {
      await apiDelete(`/api/v1/sys/oauth/providers/${encodeURIComponent(provider.id)}`)
      notice = 'Provider removed.'
      await load()
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not remove provider.'
    }
  }

  async function toggleEntity(provider: EntityProvider) {
    error = ''
    try {
      if (provider.enabled_for_entity) {
        await apiDelete('/api/v1/sys/oauth/entity-config', {
          entity_name: entityName,
          provider_id: provider.id,
        })
      } else {
        await apiPost('/api/v1/sys/oauth/entity-config', {
          entity_name: entityName,
          provider_id: provider.id,
        })
      }
      await loadEntityProviders()
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not update entity OAuth.'
    }
  }
</script>

<section class="sys-page">
  <div class="toolbar">
    <p class="muted grow-note">OAuth needs <code>MB_OAUTH_ENCRYPTION_KEY</code> (32+ characters) and the entity <code>auth.oauth</code> flag.</p>
    <button class="primary" type="button" onclick={openCreate}>+ Add provider</button>
  </div>
  {#if error}
    <p class="error-text">{error}</p>
  {/if}
  {#if notice}
    <p class="muted">{notice}</p>
  {/if}

  <div class="table-card">
    <table>
      <thead>
        <tr>
          <th>Name</th>
          <th>Client ID</th>
          <th>Preset</th>
          <th>Enabled</th>
          <th class="row-actions"></th>
        </tr>
      </thead>
      <tbody>
        {#each providers as provider (provider.id)}
          <tr>
            <td>{provider.name}</td>
            <td>{provider.client_id || '—'}</td>
            <td>{provider.is_preset ? 'yes' : 'no'}</td>
            <td>{provider.enabled ? 'yes' : 'no'}</td>
            <td class="row-actions">
              <IconBtn icon="edit" label="Edit" tone="edit" onclick={() => startEdit(provider)} />
              {#if !provider.is_preset}
                <IconBtn icon="delete" label="Delete" tone="delete" onclick={() => removeProvider(provider)} />
              {/if}
            </td>
          </tr>
        {/each}
      </tbody>
    </table>
  </div>

  <div class="card pad form-grid">
    <h3>Enable for auth entity</h3>
    <label class="stack-label">
      Entity
      <select bind:value={entityName}>
        {#each authEntities as item (item.id)}
          <option value={item.schema.name}>{item.schema.name}</option>
        {/each}
      </select>
    </label>
    {#if entityNotice}
      <p class="muted">{entityNotice}</p>
    {/if}
    {#each entityProviders as provider (provider.id)}
      <label class="toggle-row">
        <span>{provider.name}</span>
        <input
          class="switch"
          type="checkbox"
          checked={provider.enabled_for_entity}
          onchange={() => toggleEntity(provider)}
        />
      </label>
    {/each}
  </div>

  <Drawer title={editing ? `Edit ${editing.name}` : 'Add provider'} open={formOpen} onClose={closeForm}>
    <form class="form-grid" onsubmit={saveProvider}>
      {#if !editing}
        <label class="stack-label">Name <input bind:value={name} required /></label>
      {/if}
      <label class="stack-label">Client ID <input bind:value={clientId} required /></label>
      <label class="stack-label">
        Client secret
        <input type="password" bind:value={clientSecret} required={!editing} placeholder={editing ? 'Leave blank to keep' : ''} />
      </label>
      <div class="dialog-actions">
        <button class="ghost" type="button" onclick={closeForm}>Cancel</button>
        <button class="primary" type="submit">{editing ? 'Save provider' : 'Add provider'}</button>
      </div>
    </form>
  </Drawer>
</section>

<style>
  .grow-note {
    flex: 1;
    min-width: 180px;
    margin: 0;
  }

  .toolbar {
    align-items: center;
  }
</style>
