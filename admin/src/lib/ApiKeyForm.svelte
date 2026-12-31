<script lang="ts">
  import { onMount, untrack } from 'svelte'
  import { apiPost, errorMessage } from './api'
  import { ADMIN_ENTITY, expiryValue, keysPath, loadAllAdmins, type ApiKey, type KeyOwner } from './apiKeys'
  import { authState } from './auth.svelte'
  import CopyButton from './CopyButton.svelte'
  import { parseUtc } from './records'
  import RelationPicker from './RelationPicker.svelte'
  import { loadSchemas, schemaState } from './schemas.svelte'

  let {
    entity,
    ownerId = '',
    ownerLabel = '',
    onCreated,
    onClose,
  }: {
    entity: string
    ownerId?: string
    ownerLabel?: string
    onCreated?: (key: ApiKey) => void
    onClose: () => void
  } = $props()

  const isAdmin = $derived(entity === ADMIN_ENTITY)
  let label = $state(untrack(() => (ownerLabel ? `${ownerLabel} key` : entity === ADMIN_ENTITY ? 'Admin API Key' : 'API Key')))
  let userId = $state(untrack(() => ownerId || (entity === ADMIN_ENTITY ? (authState.user?.id ?? '') : '')))
  let admins = $state<KeyOwner[]>([])
  let adminSearch = $state('')
  let expires = $state('')
  let fullAccess = $state(true)
  let permissions = $state<string[]>([])
  let secret = $state('')
  let error = $state('')
  let saving = $state(false)

  const shownAdmins = $derived(
    admins.filter((admin) => admin.id === userId || admin.email.toLowerCase().includes(adminSearch.trim().toLowerCase())),
  )
  const entityNames = $derived(schemaState.items.map((item) => item.schema.name).sort())
  const sharedCaps = [
    { id: 'files:read', label: 'Read files' },
    { id: 'files:write', label: 'Write files' },
    { id: 'realtime:subscribe', label: 'Realtime' },
    { id: 'auth:self', label: 'Own session' },
    { id: 'auth:keys', label: 'Manage own API keys' },
  ]
  const adminCaps = [
    { id: 'schemas:read', label: 'Read schemas' },
    { id: 'schemas:write', label: 'Change schemas' },
    { id: 'sys:logs', label: 'Logs' },
    { id: 'sys:settings', label: 'Settings' },
    { id: 'sys:admins', label: 'Admins' },
    { id: 'sys:oauth', label: 'OAuth' },
    { id: 'sys:backups', label: 'Backups' },
    { id: 'sys:update', label: 'Updates' },
    { id: 'sys:keys', label: 'Admin API keys' },
    { id: 'metrics:read', label: 'Metrics' },
    { id: 'realtime:channels', label: 'Realtime channels' },
  ]
  const entityActions = ['list', 'get', 'add', 'update', 'delete'] as const

  onMount(() => {
    void loadSchemas(true).catch((err) => (error = errorMessage(err, 'Could not load entities.')))
    if (!isAdmin || ownerId) return
    loadAllAdmins()
      .then((items) => {
        admins = items
        if (!userId && items[0]) userId = items[0].id
      })
      .catch((err) => (error = errorMessage(err, 'Could not load admins.')))
  })

  function toggle(permission: string, on: boolean) {
    permissions = on ? [...permissions.filter((item) => item !== permission), permission] : permissions.filter((item) => item !== permission)
  }

  function preset(days: number) {
    expires = new Date(Date.now() + days * 86_400_000).toISOString().slice(0, 19)
  }

  async function submit(event: Event) {
    event.preventDefault()
    error = ''
    if (!label.trim()) {
      error = 'Enter a name for this key.'
      return
    }
    if (!userId) {
      error = 'Choose the owner of this key.'
      return
    }
    if (!fullAccess && permissions.length === 0) {
      error = 'Choose at least one permission, or leave full access on.'
      return
    }
    const expiresAt = expiryValue(expires)
    if (expiresAt && (parseUtc(expiresAt)?.getTime() ?? 0) <= Date.now()) {
      error = 'The expiry must be in the future.'
      return
    }
    saving = true
    try {
      const created = await apiPost<ApiKey>(keysPath(entity), {
        label: label.trim(),
        user_id: userId,
        permissions: fullAccess ? [] : permissions,
        expires_at: expiresAt,
      })
      secret = created.key ?? ''
      onCreated?.(created)
    } catch (err) {
      error = errorMessage(err, 'Could not create API key.')
    } finally {
      saving = false
    }
  }
</script>

{#if secret}
  <div class="form-grid">
    <p class="notice">Copy the secret now. It will not be shown again.</p>
    <code class="secret">{secret}</code>
    <div><CopyButton value={secret} label="Copy secret" /></div>
    <div class="dialog-actions">
      <button class="primary" type="button" onclick={onClose}>Done</button>
    </div>
  </div>
{:else}
  <form class="form-grid" onsubmit={submit} novalidate>
    <label class="stack-label">
      Name
      <input bind:value={label} required />
    </label>

    {#if ownerId}
      <p class="hint-text">Owner: {ownerLabel || ownerId}</p>
    {:else if isAdmin}
      <div class="stack-label">
        <span>Admin</span>
        {#if admins.length > 8}
          <input type="search" placeholder="Search admins" aria-label="Search admins" bind:value={adminSearch} />
        {/if}
        <select bind:value={userId} aria-label="Admin">
          {#each shownAdmins as admin (admin.id)}
            <option value={admin.id}>{admin.email}{admin.id === authState.user?.id ? ' (you)' : ''}</option>
          {/each}
        </select>
      </div>
    {:else}
      <RelationPicker {entity} column="id" label="User" required bind:value={userId} />
    {/if}

    <div class="stack-label">
      <label class="stack-label">
        Expires (UTC)
        <input type="datetime-local" step="1" value={expires} oninput={(event) => (expires = event.currentTarget.value)} />
      </label>
      <div class="chips">
        {#each [7, 30, 90, 365] as days (days)}
          <button class="ghost small" type="button" onclick={() => preset(days)}>{days} days</button>
        {/each}
        <button class="ghost small" type="button" onclick={() => (expires = '')}>Never</button>
      </div>
    </div>

    <div class="stack-label">
      <span>Permissions</span>
      <label class="check">
        <input type="checkbox" bind:checked={fullAccess} />
        Full access of the owner
      </label>
      <span class="hint-text">A key never gets more access than its owner. Leave full access on to match a normal sign-in.</span>
      {#if !fullAccess}
        <div class="perm-grid">
          {#each entityNames as name (name)}
            <fieldset>
              <legend>{name}</legend>
              {#each entityActions as action (action)}
                <label class="check">
                  <input
                    type="checkbox"
                    checked={permissions.includes(`entities:${name}:${action}`)}
                    onchange={(event) => toggle(`entities:${name}:${action}`, event.currentTarget.checked)}
                  />
                  {action}
                </label>
              {/each}
            </fieldset>
          {/each}
        </div>
        <div class="perm-grid">
          {#each sharedCaps as cap (cap.id)}
            <label class="check">
              <input type="checkbox" checked={permissions.includes(cap.id)} onchange={(event) => toggle(cap.id, event.currentTarget.checked)} />
              {cap.label}
            </label>
          {/each}
          {#if isAdmin}
            {#each adminCaps as cap (cap.id)}
              <label class="check">
                <input type="checkbox" checked={permissions.includes(cap.id)} onchange={(event) => toggle(cap.id, event.currentTarget.checked)} />
                {cap.label}
              </label>
            {/each}
          {/if}
        </div>
      {/if}
    </div>

    {#if error}<p class="notice bad">{error}</p>{/if}
    <div class="dialog-actions">
      <button class="ghost" type="button" onclick={onClose}>Cancel</button>
      <button class="primary" type="submit" disabled={saving}>{saving ? 'Creating…' : 'Create key'}</button>
    </div>
  </form>
{/if}

<style>
  .chips {
    display: flex;
    flex-wrap: wrap;
    gap: 0.35rem;
  }

  .check {
    display: flex;
    align-items: center;
    gap: 0.4rem;
    font-size: 0.88rem;
  }

  .perm-grid {
    display: flex;
    flex-wrap: wrap;
    gap: 0.45rem 0.8rem;
  }

  fieldset {
    margin: 0;
    padding: 0.4rem 0.55rem 0.5rem;
    border: 1px solid var(--mb-border);
    border-radius: 8px;
  }

  legend {
    padding: 0 0.2rem;
    font-size: 0.8rem;
  }
</style>
