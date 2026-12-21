<script lang="ts">
  import { apiDelete, apiGet, apiPost, ApiError } from '../lib/api'
  import IconBtn from '../lib/IconBtn.svelte'

  type ApiKey = {
    id: string
    label: string
    created?: string
    last_used?: string | null
    expires_at?: string | null
    key?: string
  }

  let keys = $state<ApiKey[]>([])
  let error = $state('')
  let notice = $state('')
  let label = $state('Admin API Key')
  let createdSecret = $state('')
  let pendingRevoke = $state<ApiKey | null>(null)

  async function load() {
    error = ''
    const data = await apiGet<ApiKey[] | { items: ApiKey[] }>('/api/v1/sys/api-keys')
    keys = Array.isArray(data) ? data : (data.items ?? [])
  }

  $effect(() => {
    void load().catch((err) => {
      error = err instanceof ApiError ? err.message : 'Could not load API keys.'
    })
  })

  async function createKey(event: Event) {
    event.preventDefault()
    error = ''
    notice = ''
    createdSecret = ''
    try {
      const created = await apiPost<ApiKey>('/api/v1/sys/api-keys', { label })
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
  <form class="card pad toolbar" onsubmit={createKey}>
    <label class="stack-label grow">
      Label
      <input bind:value={label} required />
    </label>
    <button class="primary" type="submit">Create admin key</button>
  </form>
  <p class="muted">Entity user keys are issued with that user's JWT at <code>/api/v1/auth/&lt;entity&gt;/api-keys</code>. This page manages admin keys.</p>
  {#if createdSecret}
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
          <th>Created</th>
          <th>Last used</th>
          <th class="row-actions"></th>
        </tr>
      </thead>
      <tbody>
        {#if keys.length === 0}
          <tr><td colspan="4">No admin API keys.</td></tr>
        {:else}
          {#each keys as key (key.id)}
            <tr>
              <td>{key.label}</td>
              <td>{key.created || '—'}</td>
              <td>{key.last_used || '—'}</td>
              <td class="row-actions"><IconBtn icon="revoke" label="Revoke" tone="delete" onclick={() => (pendingRevoke = key)} /></td>
            </tr>
          {/each}
        {/if}
      </tbody>
    </table>
  </div>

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
