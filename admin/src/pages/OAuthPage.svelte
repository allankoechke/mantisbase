<script lang="ts">
  import { onMount } from 'svelte'
  import { apiDelete, apiGet, apiPatch, apiPost, errorMessage } from '../lib/api'
  import { confirmAction } from '../lib/confirm.svelte'
  import CopyButton from '../lib/CopyButton.svelte'
  import Drawer from '../lib/Drawer.svelte'
  import EntityOAuth from '../lib/EntityOAuth.svelte'
  import IconBtn from '../lib/IconBtn.svelte'
  import { callbackUrl, DEFAULT_SCOPES, type OAuthProvider } from '../lib/oauth'
  import { hrefFor } from '../lib/router'
  import { loadSchemas, patchSchema, schemaState, settingsState } from '../lib/schemas.svelte'

  let providers = $state<OAuthProvider[]>([])
  let revision = $state(0)
  let entityName = $state('')
  let error = $state('')
  let notice = $state('')
  let formError = $state('')
  let saving = $state(false)
  let name = $state('')
  let clientId = $state('')
  let clientSecret = $state('')
  let discoveryUrl = $state('')
  let scopes = $state(DEFAULT_SCOPES)
  let enabled = $state(true)
  let editing = $state<OAuthProvider | null>(null)
  let formOpen = $state(false)

  const authEntities = $derived(schemaState.items.filter((item) => item.schema.type === 'auth'))
  const selected = $derived(authEntities.find((item) => item.schema.name === entityName)?.schema)
  const siteDomain = $derived(settingsState.value?.siteDomain ?? '')

  async function load() {
    error = ''
    try {
      providers = await apiGet<OAuthProvider[]>('/api/v1/sys/oauth/providers')
      revision += 1
      await loadSchemas()
      if (!entityName) entityName = authEntities[0]?.schema.name ?? ''
    } catch (err) {
      error = errorMessage(err, 'Could not load OAuth providers.')
    }
  }

  onMount(() => {
    void load()
  })

  function closeForm() {
    formOpen = false
    editing = null
  }

  function openForm(provider: OAuthProvider | null) {
    editing = provider
    name = provider?.name ?? ''
    clientId = provider?.client_id ?? ''
    clientSecret = ''
    discoveryUrl = provider?.discovery_url ?? ''
    scopes = provider?.scopes ?? DEFAULT_SCOPES
    enabled = provider?.enabled ?? true
    formError = ''
    formOpen = true
  }

  function providerPath(provider: OAuthProvider): string {
    return `/api/v1/sys/oauth/providers/${encodeURIComponent(provider.id)}`
  }

  async function saveProvider(event: Event) {
    event.preventDefault()
    formError = ''
    notice = ''
    const discovery = discoveryUrl.trim()
    const scopeList = scopes.trim().split(/[\s,]+/).filter(Boolean).join(' ')
    if (!editing && !/^[A-Za-z0-9_-]+$/.test(name.trim())) {
      formError = 'Use letters, numbers, hyphens, or underscores for the provider name.'
      return
    }
    if (!clientId.trim()) {
      formError = 'Enter a client ID.'
      return
    }
    if (!editing?.is_preset && !discovery) {
      formError = 'Custom providers need a discovery URL.'
      return
    }
    if (discovery && !/^https?:\/\/\S+$/i.test(discovery)) {
      formError = 'The discovery URL must start with http:// or https://.'
      return
    }
    saving = true
    try {
      if (editing) {
        const body: Record<string, string | boolean> = {
          client_id: clientId.trim(),
          discovery_url: discovery,
          scopes: scopeList,
          enabled,
        }
        if (clientSecret) body.client_secret = clientSecret
        await apiPatch(providerPath(editing), body)
        notice = 'Provider updated.'
      } else {
        const created = await apiPost<OAuthProvider>('/api/v1/sys/oauth/providers', {
          name: name.trim(),
          client_id: clientId.trim(),
          client_secret: clientSecret,
          discovery_url: discovery,
          scopes: scopeList || DEFAULT_SCOPES,
        })
        if (!enabled) await apiPatch(providerPath(created), { enabled: false })
        notice = 'Provider added.'
      }
      closeForm()
      await load()
    } catch (err) {
      formError = errorMessage(err, 'Could not save provider.')
    } finally {
      saving = false
    }
  }

  async function toggleEnabled(provider: OAuthProvider, input: HTMLInputElement) {
    error = ''
    notice = ''
    try {
      await apiPatch(providerPath(provider), { enabled: input.checked })
      await load()
    } catch (err) {
      input.checked = provider.enabled
      error = errorMessage(err, 'Could not update provider.')
    }
  }

  async function removeProvider(provider: OAuthProvider) {
    const ok = await confirmAction(`${provider.name} will be removed from every entity that uses it.`, {
      title: `Delete ${provider.name}?`,
      confirmLabel: 'Delete',
    })
    if (!ok) return
    error = ''
    notice = ''
    try {
      await apiDelete(providerPath(provider))
      notice = 'Provider removed.'
      await load()
    } catch (err) {
      error = errorMessage(err, 'Could not remove provider.')
    }
  }

  async function enableOnEntity() {
    if (!selected) return
    await patchSchema(selected.name, { auth: { ...selected.auth, oauth: true } })
    notice = `OAuth is enabled on ${selected.name}.`
  }
</script>

<section class="sys-page">
  <div class="toolbar">
    <p class="muted grow-note">OAuth needs <code>MB_OAUTH_ENCRYPTION_KEY</code> (32+ characters) and the entity <code>auth.oauth</code> flag.</p>
    <button class="primary" type="button" onclick={() => openForm(null)}>+ Add provider</button>
  </div>
  {#if error}
    <p class="notice bad">{error}</p>
  {/if}
  {#if notice}
    <p class="notice">{notice}</p>
  {/if}
  {#if !siteDomain}
    <p class="hint-text">
      Callback URLs use the current host until you set a site domain in <a class="link" href={hrefFor('/settings')}>General settings</a>.
    </p>
  {/if}

  <div class="table-card">
    <table>
      <thead>
        <tr>
          <th>Name</th>
          <th>Client ID</th>
          <th>Scopes</th>
          <th>Enabled</th>
          <th class="row-actions">Actions</th>
        </tr>
      </thead>
      <tbody>
        {#each providers as provider (provider.id)}
          <tr>
            <td>
              {provider.name}
              {#if provider.is_preset}<span class="badge">preset</span>{/if}
            </td>
            <td>
              {#if provider.client_id}
                <span class="mono">{provider.client_id}</span>
              {:else}
                <span class="badge bad">missing credentials</span>
              {/if}
            </td>
            <td>{provider.scopes || '—'}</td>
            <td>
              <input
                class="switch"
                type="checkbox"
                aria-label={`Enable ${provider.name}`}
                checked={provider.enabled}
                onchange={(event) => toggleEnabled(provider, event.currentTarget)}
              />
            </td>
            <td class="row-actions">
              <IconBtn icon="edit" label="Edit" tone="edit" onclick={() => openForm(provider)} />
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
    {#if authEntities.length === 0}
      <p class="hint-text">Create an auth entity to offer OAuth sign-in.</p>
    {:else}
      <label class="stack-label">
        Entity
        <select bind:value={entityName}>
          {#each authEntities as item (item.id)}
            <option value={item.schema.name}>{item.schema.name}</option>
          {/each}
        </select>
      </label>
      {#if selected}
        <EntityOAuth schema={selected} {providers} {revision} onEnable={enableOnEntity} />
      {/if}
    {/if}
  </div>

  <Drawer title={editing ? `Edit ${editing.name}` : 'Add provider'} open={formOpen} onClose={closeForm}>
    <form class="form-grid" onsubmit={saveProvider}>
      {#if !editing}
        <label class="stack-label">Name <input bind:value={name} required /></label>
      {/if}
      <label class="stack-label">Client ID <input bind:value={clientId} required /></label>
      <label class="stack-label">
        Client secret
        <input type="password" autocomplete="new-password" bind:value={clientSecret} required={!editing} placeholder={editing ? 'Leave blank to keep' : ''} />
      </label>
      <label class="stack-label">
        Discovery URL{editing?.is_preset ? '' : ' *'}
        <input type="url" bind:value={discoveryUrl} required={!editing?.is_preset} placeholder="https://issuer.example.com/.well-known/openid-configuration" />
      </label>
      <label class="stack-label">
        Scopes
        <input bind:value={scopes} placeholder={DEFAULT_SCOPES} />
        <span class="hint-text">Separate scopes with spaces.</span>
      </label>
      <label class="toggle-row">
        <span>Enabled</span>
        <input class="switch" type="checkbox" bind:checked={enabled} />
      </label>
      <div class="stack-label">
        <span>Callback URL{entityName ? ` for ${entityName}` : ''}</span>
        <code class="mono callback">{callbackUrl(entityName, name.trim())}</code>
        <div><CopyButton value={callbackUrl(entityName, name.trim())} label="Copy callback" /></div>
      </div>
      {#if formError}<p class="notice bad">{formError}</p>{/if}
      <div class="dialog-actions">
        <button class="ghost" type="button" onclick={closeForm}>Cancel</button>
        <button class="primary" type="submit" disabled={saving}>{editing ? 'Save provider' : 'Add provider'}</button>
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

  .callback {
    word-break: break-all;
    font-size: 0.8rem;
  }
</style>
