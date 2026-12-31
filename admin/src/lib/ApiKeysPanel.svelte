<script lang="ts">
  import { untrack, type Snippet } from 'svelte'
  import { apiDelete, apiGet, errorMessage } from './api'
  import ApiKeyForm from './ApiKeyForm.svelte'
  import { ADMIN_ENTITY, expiryStatus, keysPath, ownerLabels, type ApiKey } from './apiKeys'
  import { confirmAction } from './confirm.svelte'
  import Drawer from './Drawer.svelte'
  import IconBtn from './IconBtn.svelte'
  import { followLink, hrefFor, recordPath } from './router'

  let {
    entity,
    userId = '',
    userLabel = '',
    createTick = 0,
    showCreate = true,
    leading,
  }: {
    entity: string
    userId?: string
    userLabel?: string
    createTick?: number
    showCreate?: boolean
    leading?: Snippet
  } = $props()

  let keys = $state<ApiKey[]>([])
  let owners = $state<Record<string, string>>({})
  let loading = $state(true)
  let error = $state('')
  let notice = $state('')
  let search = $state('')
  let createOpen = $state(false)
  let requestId = 0

  const isAdmin = $derived(entity === ADMIN_ENTITY)
  const visible = $derived.by(() => {
    const term = search.trim().toLowerCase()
    if (!term) return keys
    return keys.filter((key) =>
      [key.label, key.user_id, owners[key.user_id ?? ''], ...(key.permissions ?? [])]
        .some((value) => String(value ?? '').toLowerCase().includes(term)),
    )
  })

  async function load() {
    const id = ++requestId
    const target = entity
    const owner = userId
    loading = true
    error = ''
    try {
      const query = owner && target !== ADMIN_ENTITY ? `?user_id=${encodeURIComponent(owner)}` : ''
      const data = await apiGet<ApiKey[] | { items: ApiKey[] }>(`${keysPath(target)}${query}`)
      let items = Array.isArray(data) ? data : (data.items ?? [])
      if (owner) items = items.filter((key) => key.user_id === owner)
      items = [...items].sort((a, b) => String(b.created ?? '').localeCompare(String(a.created ?? '')))
      if (id !== requestId) return
      keys = items
      if (!owner) {
        const labels = await ownerLabels(target, items.map((key) => key.user_id ?? '')).catch(() => ({}))
        if (id === requestId) owners = labels
      }
    } catch (err) {
      if (id !== requestId) return
      error = errorMessage(err, 'Could not load API keys.')
      keys = []
    } finally {
      if (id === requestId) loading = false
    }
  }

  $effect(() => {
    entity
    userId
    untrack(() => {
      keys = []
      owners = {}
      notice = ''
      createOpen = false
      void load()
    })
  })

  let handledCreateTick = untrack(() => createTick)
  $effect(() => {
    if (createTick === handledCreateTick) return
    handledCreateTick = createTick
    if (createTick > 0) createOpen = true
  })

  async function revoke(key: ApiKey) {
    const ok = await confirmAction('Anything using this key loses access immediately.', {
      title: `Revoke ${key.label}?`,
      confirmLabel: 'Revoke',
    })
    if (!ok) return
    notice = ''
    try {
      await apiDelete(keysPath(entity, key.id))
      await load()
      notice = 'API key revoked.'
    } catch (err) {
      error = errorMessage(err, 'Could not revoke API key.')
    }
  }
</script>

<div class="keys">
  <div class="toolbar">
    {@render leading?.()}
    <input class="search" type="search" placeholder="Filter API keys" aria-label="Filter API keys" bind:value={search} />
    <span class="spacer"></span>
    <IconBtn icon="reload" label="Reload API keys" onclick={load} />
    {#if showCreate}
      <button class="primary" type="button" onclick={() => (createOpen = true)}>Create API key</button>
    {/if}
  </div>
  {#if error}<p class="notice bad">{error}</p>{/if}
  {#if notice}<p class="notice">{notice}</p>{/if}

  {#if loading && keys.length === 0}
    <p class="muted">Loading API keys…</p>
  {:else}
    <div class="table-card">
      <table>
        <thead>
          <tr>
            <th>Label</th>
            {#if !userId}<th>{isAdmin ? 'Admin' : 'User'}</th>{/if}
            <th>Permissions</th>
            <th>Expires</th>
            <th>Created</th>
            <th>Last used</th>
            <th class="row-actions">Actions</th>
          </tr>
        </thead>
        <tbody>
          {#each visible as key (key.id)}
            <tr>
              <td>{key.label}</td>
              {#if !userId}
                <td>
                  {#if key.user_id && !isAdmin}
                    <a class="link" href={hrefFor(recordPath(entity, key.user_id))} onclick={(event) => followLink(event, recordPath(entity, key.user_id))}>
                      {owners[key.user_id] ?? key.user_id}
                    </a>
                  {:else}
                    {(key.user_id && owners[key.user_id]) || key.user_id || '—'}
                  {/if}
                </td>
              {/if}
              <td>
                {#if key.permissions?.length}
                  <span class="perms">
                    {#each key.permissions as permission, index (index)}
                      <span class="badge">{typeof permission === 'string' ? permission : JSON.stringify(permission)}</span>
                    {/each}
                  </span>
                {:else}
                  <span class="badge">Full access</span>
                {/if}
              </td>
              <td>{@render expiry(key.expires_at, expiryStatus(key.expires_at))}</td>
              <td>{key.created || '—'}</td>
              <td>{key.last_used || 'Never'}</td>
              <td class="row-actions"><IconBtn icon="revoke" label="Revoke" tone="delete" onclick={() => revoke(key)} /></td>
            </tr>
          {:else}
            <tr><td colspan={userId ? 6 : 7}>{keys.length ? 'No API keys match this filter.' : 'No API keys.'}</td></tr>
          {/each}
        </tbody>
      </table>
    </div>
  {/if}
</div>

{#snippet expiry(value: string | null | undefined, status: { label: string; tone: string })}
  <span class="expiry">
    {#if value}<span>{value}</span>{/if}
    <span class={['badge', status.tone]}>{status.label}</span>
  </span>
{/snippet}

<Drawer title="Create API key" open={createOpen} onClose={() => (createOpen = false)}>
  {#if createOpen}
    <ApiKeyForm {entity} ownerId={userId} ownerLabel={userLabel} onCreated={() => void load()} onClose={() => (createOpen = false)} />
  {/if}
</Drawer>

<style>
  .keys {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: 0.75rem;
  }

  .spacer {
    flex: 1;
  }

  .perms {
    display: flex;
    flex-wrap: wrap;
    gap: 0.25rem;
  }

  .expiry {
    display: flex;
    align-items: center;
    gap: 0.4rem;
    white-space: nowrap;
  }
</style>
