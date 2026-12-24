<script lang="ts">
  import { apiDelete, apiGet, apiPost, ApiError } from '../lib/api'
  import Drawer from '../lib/Drawer.svelte'
  import IconBtn from '../lib/IconBtn.svelte'
  import type { ListPage } from '../lib/types'

  type ApiKey = {
    id: string
    label: string
    user_id?: string
    created?: string
    last_used?: string | null
    expires_at?: string | null
    key?: string
  }

  type Admin = {
    id: string
    email: string
  }

  let {
    createTick = 0,
  }: {
    createTick?: number
  } = $props()

  let keys = $state<ApiKey[]>([])
  let admins = $state<Admin[]>([])
  let error = $state('')
  let notice = $state('')
  let label = $state('Admin API Key')
  let userId = $state('')
  let createdSecret = $state('')
  let pendingRevoke = $state<ApiKey | null>(null)
  let createOpen = $state(false)

  const adminEmails = $derived(Object.fromEntries(admins.map((admin) => [admin.id, admin.email])))

  async function load() {
    error = ''
    const [data, adminPage] = await Promise.all([
      apiGet<ApiKey[] | { items: ApiKey[] }>('/api/v1/sys/api-keys'),
      apiGet<ListPage<Admin>>('/api/v1/sys/admins?limit=50'),
    ])
    keys = Array.isArray(data) ? data : (data.items ?? [])
    admins = adminPage.items ?? []
  }

  $effect(() => {
    void load().catch((err) => {
      error = err instanceof ApiError ? err.message : 'Could not load API keys.'
    })
  })

  let handledCreateTick = 0
  $effect(() => {
    if (createTick === handledCreateTick) return
    handledCreateTick = createTick
    if (createTick > 0) openCreate()
  })

  function openCreate() {
    label = 'Admin API Key'
    userId = ''
    createdSecret = ''
    createOpen = true
  }

  function closeCreate() {
    createOpen = false
  }

  async function createKey(event: Event) {
    event.preventDefault()
    error = ''
    notice = ''
    createdSecret = ''
    try {
      const body: Record<string, string> = { label }
      if (userId) body.user_id = userId
      const created = await apiPost<ApiKey>('/api/v1/sys/api-keys', body)
      createdSecret = created.key ?? ''
      notice = 'Copy the secret now. It will not be shown again.'
      await load()
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not create API key.'
    }
  }

  async function revoke() {
    if (!pendingRevoke) return
    try {
      await apiDelete(`/api/v1/sys/api-keys/${encodeURIComponent(pendingRevoke.id)}`)
      pendingRevoke = null
      notice = 'API key revoked.'
      await load()
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not revoke API key.'
    }
  }
</script>

<section class="sys-page">
  <p class="muted">Entity user keys are issued with that user's JWT at <code>/api/v1/auth/&lt;entity&gt;/api-keys</code>. This page manages admin keys.</p>
  {#if createdSecret && !createOpen}
    <div class="card pad">
      <p>New secret</p>
      <code class="secret">{createdSecret}</code>
    </div>
  {/if}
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
          <th>Label</th>
          <th>Admin</th>
          <th>Created</th>
          <th>Last used</th>
          <th class="row-actions"></th>
        </tr>
      </thead>
      <tbody>
        {#if keys.length === 0}
          <tr><td colspan="5">No admin API keys.</td></tr>
        {:else}
          {#each keys as key (key.id)}
            <tr>
              <td>{key.label}</td>
              <td>{(key.user_id && adminEmails[key.user_id]) || key.user_id || '—'}</td>
              <td>{key.created || '—'}</td>
              <td>{key.last_used || '—'}</td>
              <td class="row-actions"><IconBtn icon="revoke" label="Revoke" tone="delete" onclick={() => (pendingRevoke = key)} /></td>
            </tr>
          {/each}
        {/if}
      </tbody>
    </table>
  </div>

  <Drawer title="Create API key" open={createOpen} onClose={closeCreate}>
    <form class="form-grid" onsubmit={createKey}>
      <label class="stack-label">
        Name
        <input bind:value={label} required />
      </label>
      <label class="stack-label">
        Admin
        <select bind:value={userId}>
          <option value="">Current admin</option>
          {#each admins as admin (admin.id)}
            <option value={admin.id}>{admin.email}</option>
          {/each}
        </select>
      </label>
      {#if createdSecret}
        <div>
          <p class="muted">Copy the secret now. It will not be shown again.</p>
          <code class="secret">{createdSecret}</code>
        </div>
      {/if}
      <div class="dialog-actions">
        <button class="ghost" type="button" onclick={closeCreate}>Close</button>
        <button class="primary" type="submit">Create key</button>
      </div>
    </form>
  </Drawer>

  {#if pendingRevoke}
    <div class="dialog-backdrop">
      <div class="dialog">
        <h2>Revoke {pendingRevoke.label}?</h2>
        <div class="dialog-actions">
          <button class="ghost" type="button" onclick={() => (pendingRevoke = null)}>Cancel</button>
          <button class="danger" type="button" onclick={revoke}>Revoke</button>
        </div>
      </div>
    </div>
  {/if}
</section>
