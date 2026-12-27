<script lang="ts">
  import { onMount, untrack } from 'svelte'
  import { apiDelete, apiGet, apiPatch, apiPost, errorMessage } from '../lib/api'
  import { authState, logout } from '../lib/auth.svelte'
  import { confirmAction } from '../lib/confirm.svelte'
  import Drawer from '../lib/Drawer.svelte'
  import IconBtn from '../lib/IconBtn.svelte'
  import Pager from '../lib/Pager.svelte'
  import { navigate } from '../lib/router'
  import { settingsState } from '../lib/schemas.svelte'
  import { VALIDATORS, type ListPage } from '../lib/types'

  let {
    createTick = 0,
  }: {
    createTick?: number
  } = $props()

  type Admin = {
    id: string
    email: string
    avatar_url?: string | null
    created?: string
    updated?: string
  }

  type ApiKey = {
    id: string
    key?: string
    label: string
  }

  type SortField = 'email' | 'created' | 'updated'

  let page = $state<ListPage<Admin> | null>(null)
  let error = $state('')
  let formError = $state('')
  let notice = $state('')
  let loading = $state(true)
  let saving = $state(false)
  let cursorStack = $state<string[]>([])
  let after = $state('')
  let search = $state('')
  let sortField = $state<SortField>('created')
  let sortDesc = $state(false)
  let creating = $state(false)
  let editing = $state<Admin | null>(null)
  let email = $state('')
  let avatar = $state('')
  let password = $state('')
  let confirmPassword = $state('')
  let keyAdmin = $state<Admin | null>(null)
  let keyLabel = $state('')
  let createdSecret = $state('')
  let requestId = 0

  const registrationOff = $derived(Boolean(settingsState.value?.disableAdminRegistration))
  const passwordRule = VALIDATORS['@password']

  async function loadPage(nextAfter = after) {
    const id = ++requestId
    loading = true
    error = ''
    try {
      const params = new URLSearchParams({ limit: '50', sort: `${sortField}:${sortDesc ? 'desc' : 'asc'}` })
      if (nextAfter) params.set('after', nextAfter)
      const term = search.trim().slice(0, 100)
      if (term) {
        let wildcards = 0
        const safe = term.replace(/[%_]/g, (char) => (++wildcards <= 6 ? char : ''))
        params.set('filter', JSON.stringify({ email: { like: `%${safe}%` } }))
      }
      const next = await apiGet<ListPage<Admin>>(`/api/v1/sys/admins?${params}`)
      if (id !== requestId) return
      page = next
      after = nextAfter
    } catch (err) {
      if (id !== requestId) return
      error = errorMessage(err, 'Could not load admins.')
      page = null
    } finally {
      if (id === requestId) loading = false
    }
  }

  function resetPage() {
    cursorStack = []
    void loadPage('')
  }

  onMount(() => {
    void loadPage('')
  })

  let searchTimer: ReturnType<typeof setTimeout> | undefined
  function onSearch() {
    clearTimeout(searchTimer)
    searchTimer = setTimeout(resetPage, 250)
  }

  function sortBy(field: SortField) {
    if (sortField === field) sortDesc = !sortDesc
    else {
      sortField = field
      sortDesc = false
    }
    resetPage()
  }

  let handledCreateTick = untrack(() => createTick)
  $effect(() => {
    if (createTick === handledCreateTick) return
    handledCreateTick = createTick
    if (createTick > 0) untrack(openCreate)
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
    if (registrationOff) return
    email = ''
    avatar = ''
    password = ''
    confirmPassword = ''
    formError = ''
    creating = true
    editing = null
  }

  function openEdit(admin: Admin) {
    email = admin.email
    avatar = admin.avatar_url ?? ''
    password = ''
    confirmPassword = ''
    formError = ''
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
    formError = ''
  }

  function closeKey() {
    keyAdmin = null
    createdSecret = ''
  }

  function validate(): string {
    const address = email.trim()
    if (!VALIDATORS['@email'].pattern.test(address)) return 'Enter a valid email address.'
    const url = avatar.trim()
    if (url && !/^https?:\/\/\S+$/i.test(url)) return 'Avatar URL must start with http:// or https://.'
    if (creating || password) {
      if (!passwordRule.pattern.test(password)) return `Password: ${passwordRule.hint}`
      if (password !== confirmPassword) return 'The passwords do not match.'
    }
    return ''
  }

  async function saveAdmin(event: Event) {
    event.preventDefault()
    notice = ''
    formError = validate()
    if (formError) return
    saving = true
    try {
      const url = avatar.trim()
      if (creating) {
        const body: Record<string, unknown> = { email: email.trim(), password }
        if (url) body.avatar_url = url
        await apiPost('/api/v1/sys/admins', body)
        notice = 'Admin created.'
      } else if (editing) {
        const body: Record<string, unknown> = {}
        if (email.trim() !== editing.email) body.email = email.trim()
        if (url !== (editing.avatar_url ?? '')) body.avatar_url = url || null
        if (password) body.password = password
        if (Object.keys(body).length > 0) {
          const updated = await apiPatch<Admin>(`/api/v1/sys/admins/${encodeURIComponent(editing.id)}`, body)
          if (authState.user?.id === editing.id) {
            authState.user = { ...authState.user, email: updated.email, avatar_url: updated.avatar_url }
          }
          notice = 'Admin updated.'
        }
      }
      closeAdminForm()
      await loadPage(after)
    } catch (err) {
      formError = errorMessage(err, 'Could not save admin.')
    } finally {
      saving = false
    }
  }

  async function createAdminKey(event: Event) {
    event.preventDefault()
    if (!keyAdmin) return
    formError = ''
    createdSecret = ''
    try {
      const created = await apiPost<ApiKey>('/api/v1/sys/api-keys', {
        label: keyLabel,
        user_id: keyAdmin.id,
      })
      createdSecret = created.key ?? ''
    } catch (err) {
      formError = errorMessage(err, 'Could not create API key.')
    }
  }

  async function removeAdmin(admin: Admin) {
    const self = admin.id === authState.user?.id
    const ok = await confirmAction(
      self
        ? 'This is the account you are signed in with. Deleting it signs you out and removes your access.'
        : `${admin.email} will lose access to the dashboard.`,
      { title: self ? 'Delete your own admin account?' : `Delete ${admin.email}?`, confirmLabel: 'Delete' },
    )
    if (!ok) return
    error = ''
    notice = ''
    try {
      await apiDelete(`/api/v1/sys/admins/${encodeURIComponent(admin.id)}`)
      if (self) {
        await logout()
        navigate('/login', true)
        return
      }
      notice = 'Admin deleted.'
      resetPage()
    } catch (err) {
      error = errorMessage(err, 'Could not delete admin.')
    }
  }
</script>

{#snippet header(field: SortField, label: string)}
  <th aria-sort={sortField === field ? (sortDesc ? 'descending' : 'ascending') : undefined}>
    <button class="sort-btn" type="button" onclick={() => sortBy(field)}>
      {label}{sortField === field ? (sortDesc ? ' ↓' : ' ↑') : ''}
    </button>
  </th>
{/snippet}

<section class="sys-page">
  <div class="toolbar">
    <input class="search" type="search" placeholder="Search admins by email" aria-label="Search admins" bind:value={search} oninput={onSearch} />
    {#if registrationOff}
      <span class="muted">Creating admins is turned off in settings.</span>
    {/if}
  </div>
  {#if error}
    <p class="notice bad">{error}</p>
  {/if}
  {#if notice}
    <p class="notice">{notice}</p>
  {/if}
  {#if loading && !page}
    <p class="muted">Loading admins…</p>
  {:else}
    <div class="table-card">
      <table>
        <thead>
          <tr>
            {@render header('email', 'Email')}
            <th>ID</th>
            {@render header('created', 'Created')}
            {@render header('updated', 'Updated')}
            <th class="row-actions">Actions</th>
          </tr>
        </thead>
        <tbody>
          {#if !page || page.items.length === 0}
            <tr><td colspan="5">{search ? 'No admins match this search.' : 'No admins.'}</td></tr>
          {:else}
            {#each page.items as admin (admin.id)}
              <tr>
                <td>
                  <span class="admin-cell">
                    {#if admin.avatar_url}
                      <img src={admin.avatar_url} alt="" referrerpolicy="no-referrer" loading="lazy" />
                    {:else}
                      <span class="avatar" aria-hidden="true">{admin.email.slice(0, 1).toUpperCase()}</span>
                    {/if}
                    {admin.email}
                    {#if admin.id === authState.user?.id}<span class="badge ok">You</span>{/if}
                  </span>
                </td>
                <td class="mono">{admin.id}</td>
                <td>{admin.created ?? '—'}</td>
                <td>{admin.updated ?? '—'}</td>
                <td class="row-actions">
                  <IconBtn icon="key" label="Create API key" tone="accent" onclick={() => openKey(admin)} />
                  <IconBtn icon="edit" label="Edit" tone="edit" onclick={() => openEdit(admin)} />
                  <IconBtn icon="delete" label="Delete" tone="delete" onclick={() => removeAdmin(admin)} />
                </td>
              </tr>
            {/each}
          {/if}
        </tbody>
      </table>
    </div>
    <Pager
      page={cursorStack.length + 1}
      count={page?.items_count ?? 0}
      hasNext={Boolean(page?.has_more)}
      onPrev={prevPage}
      onNext={nextPage}
    />
  {/if}

  <Drawer title={creating ? 'New admin' : 'Edit admin'} open={creating || Boolean(editing)} onClose={closeAdminForm}>
    <form class="form-grid" onsubmit={saveAdmin} novalidate>
      <label class="stack-label">Email <input type="email" bind:value={email} required /></label>
      <label class="stack-label">Avatar URL <input type="url" bind:value={avatar} placeholder="https://" /></label>
      <label class="stack-label">
        Password
        <input type="password" autocomplete="new-password" bind:value={password} required={creating} placeholder={editing ? 'Leave blank to keep' : ''} />
        <span class="hint-text">{passwordRule.hint}</span>
      </label>
      {#if creating || password}
        <label class="stack-label">
          Confirm password
          <input type="password" autocomplete="new-password" bind:value={confirmPassword} />
        </label>
      {/if}
      {#if formError}<p class="notice bad">{formError}</p>{/if}
      <div class="dialog-actions">
        <button class="ghost" type="button" onclick={closeAdminForm}>Cancel</button>
        <button class="primary" type="submit" disabled={saving}>{saving ? 'Saving…' : 'Save'}</button>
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
      {#if formError}<p class="notice bad">{formError}</p>{/if}
      <div class="dialog-actions">
        <button class="ghost" type="button" onclick={closeKey}>Close</button>
        <button class="primary" type="submit">Create key</button>
      </div>
    </form>
  </Drawer>
</section>

<style>
  .admin-cell {
    display: flex;
    align-items: center;
    gap: 0.5rem;
  }

  img,
  .avatar {
    width: 26px;
    height: 26px;
    border-radius: 50%;
    object-fit: cover;
    flex: 0 0 auto;
  }

  .avatar {
    display: grid;
    place-items: center;
    background: var(--mb-border);
    font-size: 0.75rem;
    font-weight: 600;
  }

  .sort-btn {
    border: 0;
    background: transparent;
    color: inherit;
    font-weight: inherit;
    padding: 0;
    cursor: pointer;
  }

  .sort-btn:hover {
    color: var(--mb-accent);
  }
</style>
