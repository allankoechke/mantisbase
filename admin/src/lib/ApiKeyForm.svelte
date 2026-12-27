<script lang="ts">
  import { onMount, untrack } from 'svelte'
  import { apiPost, errorMessage } from './api'
  import { ADMIN_ENTITY, expiryValue, keysPath, loadAllAdmins, type ApiKey, type KeyOwner } from './apiKeys'
  import { authState } from './auth.svelte'
  import CopyButton from './CopyButton.svelte'
  import { parseUtc } from './records'
  import RelationPicker from './RelationPicker.svelte'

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
  let permissions = $state<string[]>([])
  let permissionInput = $state('')
  let secret = $state('')
  let error = $state('')
  let saving = $state(false)

  const shownAdmins = $derived(
    admins.filter((admin) => admin.id === userId || admin.email.toLowerCase().includes(adminSearch.trim().toLowerCase())),
  )

  onMount(() => {
    if (!isAdmin || ownerId) return
    loadAllAdmins()
      .then((items) => {
        admins = items
        if (!userId && items[0]) userId = items[0].id
      })
      .catch((err) => (error = errorMessage(err, 'Could not load admins.')))
  })

  function addPermission() {
    const next = permissionInput
      .split(',')
      .map((item) => item.trim())
      .filter((item) => item && !permissions.includes(item))
    permissions = [...permissions, ...new Set(next)]
    permissionInput = ''
  }

  function preset(days: number) {
    expires = new Date(Date.now() + days * 86_400_000).toISOString().slice(0, 19)
  }

  async function submit(event: Event) {
    event.preventDefault()
    error = ''
    addPermission()
    if (!label.trim()) {
      error = 'Enter a name for this key.'
      return
    }
    if (!userId) {
      error = 'Choose the owner of this key.'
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
        permissions,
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
      <label class="stack-label">
        Permissions
        <input
          bind:value={permissionInput}
          placeholder="Type a permission and press Enter"
          onkeydown={(event) => {
            if (event.key === 'Enter' || event.key === ',') {
              event.preventDefault()
              addPermission()
            }
          }}
          onblur={addPermission}
        />
      </label>
      {#if permissions.length > 0}
        <div class="chips">
          {#each permissions as permission (permission)}
            <button
              class="ghost small"
              type="button"
              aria-label={`Remove ${permission}`}
              onclick={() => (permissions = permissions.filter((item) => item !== permission))}
            >
              {permission} ×
            </button>
          {/each}
        </div>
      {/if}
      <span class="hint-text">Permissions are stored with the key. The server does not enforce them yet.</span>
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

  .small {
    min-height: 0;
    padding: 0.15rem 0.5rem;
    font-size: 0.8rem;
  }
</style>
