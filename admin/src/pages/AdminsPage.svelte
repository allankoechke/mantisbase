<script lang="ts">
  import { apiDelete, apiGet, apiPatch, apiPost, ApiError } from '../lib/api'
  import Drawer from '../lib/Drawer.svelte'
  import IconBtn from '../lib/IconBtn.svelte'
  import type { ListPage } from '../lib/types'

  let {
    createTick = 0,
  }: {
    createTick?: number
  } = $props()

  type Admin = {
    id: string
    email: string
    created?: string
    updated?: string
  }

  type ApiKey = {
    id: string
    key?: string
    label: string
  }

  let page = $state<ListPage<Admin> | null>(null)
  let error = $state('')
  let notice = $state('')
  let loading = $state(true)
  let cursorStack = $state<string[]>([])
  let after = $state('')
  let creating = $state(false)
  let editing = $state<Admin | null>(null)
  let pendingDelete = $state<Admin | null>(null)
  let email = $state('')
  let password = $state('')
  let keyAdmin = $state<Admin | null>(null)
  let keyLabel = $state('')
  let createdSecret = $state('')

  async function loadPage(nextAfter = after) {
    loading = true
    error = ''
    try {
      const params = new URLSearchParams({ limit: '50' })
      if (nextAfter) params.set('after', nextAfter)
      page = await apiGet<ListPage<Admin>>(`/api/v1/sys/admins?${params}`)
      after = nextAfter
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not load admins.'
      page = null
    } finally {
      loading = false
    }
  }

  $effect(() => {
    void loadPage('')
  })

  let handledCreateTick = 0
  $effect(() => {
    if (createTick === handledCreateTick) return
    handledCreateTick = createTick
    if (createTick > 0) openCreate()
  })

  function nextPage() {
    if (!page?.has_more || !page.cursor) return
    cursorStack = [...cursorStack, after]
    void loadPage(page.cursor)
  }

  function prevPage() {
    const previous = cursorStack.at(-1)
    if (previous === undefined) return
    cursorStack = cursorStack.slice(0, -1)
    void loadPage(previous)
  }

  function openCreate() {
    email = ''
    password = ''
    creating = true
    editing = null
  }

  function openEdit(admin: Admin) {
    email = admin.email
    password = ''
    editing = admin
    creating = false
  }

  function closeAdminForm() {
    creating = false
    editing = null
  }

  function openKey(admin: Admin) {
    keyAdmin = admin
    keyLabel = `${admin.email} key`
    createdSecret = ''
  }

  function closeKey() {
    keyAdmin = null
    createdSecret = ''
  }

  async function saveAdmin(event: Event) {
    event.preventDefault()
    error = ''
    notice = ''
    try {
      if (creating) {
        await apiPost('/api/v1/sys/admins', { email, password })
        notice = 'Admin created.'
      } else if (editing) {
        const body: Record<string, string> = { email }
        if (password) body.password = password
        await apiPatch(`/api/v1/sys/admins/${encodeURIComponent(editing.id)}`, body)
        notice = 'Admin updated.'
      }
      closeAdminForm()
      cursorStack = []
      await loadPage('')
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not save admin.'
    }
  }

  async function createAdminKey(event: Event) {
    event.preventDefault()
    if (!keyAdmin) return
    error = ''
    notice = ''
    createdSecret = ''
    try {
      const created = await apiPost<ApiKey>('/api/v1/sys/api-keys', {
        label: keyLabel,
        user_id: keyAdmin.id,
      })
      createdSecret = created.key ?? ''
      notice = 'Copy the secret now. It will not be shown again.'
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not create API key.'
    }
  }

  async function confirmDelete() {
    if (!pendingDelete) return
    try {
      await apiDelete(`/api/v1/sys/admins/${encodeURIComponent(pendingDelete.id)}`)
      pendingDelete = null
      notice = 'Admin deleted.'
      cursorStack = []
      await loadPage('')
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not delete admin.'
    }
  }
</script>

<section class="sys-page">
  {#if error}
    <p class="error-text">{error}</p>
  {/if}
  {#if notice}
    <p class="muted">{notice}</p>
  {/if}
  {#if createdSecret && !keyAdmin}
    <div class="card pad">
      <p>New secret</p>
      <code class="secret">{createdSecret}</code>
    </div>
  {/if}
  {#if loading && !page}
    <p class="muted">Loading admins…</p>
  {:else}
    <div class="table-card">
      <table>
        <thead>
          <tr>
            <th>Email</th>
            <th>ID</th>
            <th class="row-actions">Actions</th>
          </tr>
        </thead>
        <tbody>
          {#if !page || page.items.length === 0}
            <tr><td colspan="3">No admins.</td></tr>
          {:else}
            {#each page.items as admin (admin.id)}
              <tr>
                <td>{admin.email}</td>
                <td>{admin.id}</td>
                <td class="row-actions">
                  <IconBtn icon="key" label="Create API key" tone="accent" onclick={() => openKey(admin)} />
                  <IconBtn icon="edit" label="Edit" tone="edit" onclick={() => openEdit(admin)} />
                  <IconBtn icon="delete" label="Delete" tone="delete" onclick={() => (pendingDelete = admin)} />
                </td>
              </tr>
            {/each}
          {/if}
        </tbody>
      </table>
    </div>
    <div class="pager">
      <button class="ghost" type="button" onclick={prevPage} disabled={cursorStack.length === 0}>Previous</button>
      <button class="ghost" type="button" onclick={nextPage} disabled={!page?.has_more}>Next</button>
    </div>
  {/if}

  <Drawer title={creating ? 'New admin' : 'Edit admin'} open={creating || Boolean(editing)} onClose={closeAdminForm}>
    <form class="form-grid" onsubmit={saveAdmin}>
      <label class="stack-label">Email <input type="email" bind:value={email} required /></label>
      <label class="stack-label">
        Password
        <input type="password" bind:value={password} required={creating} placeholder={editing ? 'Leave blank to keep' : ''} />
      </label>
      <div class="dialog-actions">
        <button class="ghost" type="button" onclick={closeAdminForm}>Cancel</button>
        <button class="primary" type="submit">Save</button>
      </div>
    </form>
  </Drawer>

  <Drawer title={keyAdmin ? `API key for ${keyAdmin.email}` : 'API key'} open={Boolean(keyAdmin)} onClose={closeKey}>
    <form class="form-grid" onsubmit={createAdminKey}>
      <p class="muted">This key is attached to {keyAdmin?.email}.</p>
      <label class="stack-label">
        Name
        <input bind:value={keyLabel} required />
      </label>
      {#if createdSecret}
        <div>
          <p class="muted">Copy the secret now. It will not be shown again.</p>
          <code class="secret">{createdSecret}</code>
        </div>
      {/if}
      <div class="dialog-actions">
        <button class="ghost" type="button" onclick={closeKey}>Close</button>
        <button class="primary" type="submit">Create key</button>
      </div>
    </form>
  </Drawer>

  {#if pendingDelete}
    <div class="dialog-backdrop">
      <div class="dialog">
        <h2>Delete {pendingDelete.email}?</h2>
        <div class="dialog-actions">
          <button class="ghost" type="button" onclick={() => (pendingDelete = null)}>Cancel</button>
          <button class="danger" type="button" onclick={confirmDelete}>Delete</button>
        </div>
      </div>
    </div>
  {/if}
</section>
