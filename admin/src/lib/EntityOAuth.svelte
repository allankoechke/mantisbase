<script lang="ts">
  import { untrack } from 'svelte'
  import { apiDelete, apiGet, apiPost, errorMessage } from './api'
  import CopyButton from './CopyButton.svelte'
  import { callbackUrl, type EntityProvider, type OAuthProvider } from './oauth'
  import { settingsState } from './schemas.svelte'
  import type { EntitySchema } from './types'

  let {
    schema,
    providers = null,
    revision = 0,
    onEnable,
  }: {
    schema: EntitySchema
    providers?: OAuthProvider[] | null
    revision?: number
    onEnable?: () => Promise<void>
  } = $props()

  let items = $state<EntityProvider[]>([])
  let all = $state<OAuthProvider[]>([])
  let error = $state('')
  let loading = $state(false)
  let busy = $state(false)
  let requestId = 0

  const enabled = $derived(Boolean(schema.auth?.oauth))
  const apiOff = $derived(schema.has_api === false)
  const catalog = $derived(providers ?? all)

  async function load() {
    const id = ++requestId
    error = ''
    if (!enabled || apiOff) {
      items = []
      return
    }
    loading = true
    try {
      const [next, list] = await Promise.all([
        apiGet<EntityProvider[]>(`/api/v1/auth/${encodeURIComponent(schema.name)}/oauth/providers`),
        providers ? Promise.resolve(providers) : apiGet<OAuthProvider[]>('/api/v1/sys/oauth/providers'),
      ])
      if (id !== requestId) return
      items = next
      all = list
    } catch (err) {
      if (id !== requestId) return
      items = []
      error = errorMessage(err, 'Could not load OAuth providers.')
    } finally {
      if (id === requestId) loading = false
    }
  }

  $effect(() => {
    schema.name
    enabled
    apiOff
    revision
    untrack(() => void load())
  })

  async function toggle(provider: EntityProvider, input: HTMLInputElement) {
    error = ''
    const body = { entity_name: schema.name, provider_id: provider.id }
    try {
      if (input.checked) await apiPost('/api/v1/sys/oauth/entity-config', body)
      else await apiDelete('/api/v1/sys/oauth/entity-config', body)
      provider.enabled_for_entity = input.checked
    } catch (err) {
      input.checked = provider.enabled_for_entity
      error = errorMessage(err, 'Could not update entity OAuth.')
    }
  }

  async function enable() {
    if (!onEnable) return
    busy = true
    error = ''
    try {
      await onEnable()
    } catch (err) {
      error = errorMessage(err, 'Could not enable OAuth.')
    } finally {
      busy = false
    }
  }

  function missingCredentials(id: string): boolean {
    const provider = catalog.find((item) => item.id === id)
    return Boolean(provider && !provider.client_id)
  }
</script>

<div class="entity-oauth">
  {#if apiOff}
    <p class="hint-text">Turn on the REST API for {schema.name} to configure its OAuth providers.</p>
  {:else if !enabled}
    <p class="hint-text">OAuth is turned off for {schema.name}.</p>
    {#if onEnable}
      <div>
        <button class="ghost" type="button" disabled={busy || settingsState.value?.disableSchemaMutations} onclick={enable}>
          Enable OAuth on {schema.name}
        </button>
      </div>
    {:else}
      <p class="hint-text">Turn on OAuth and save the auth methods to choose providers.</p>
    {/if}
  {:else if loading && items.length === 0}
    <p class="hint-text">Loading providers…</p>
  {:else}
    {#each items as provider (provider.id)}
      <div class="provider">
        <label class="toggle-row">
          <span>
            {provider.name}
            {#if missingCredentials(provider.id)}<span class="badge bad">missing credentials</span>{/if}
          </span>
          <input
            class="switch"
            type="checkbox"
            checked={provider.enabled_for_entity}
            onchange={(event) => toggle(provider, event.currentTarget)}
          />
        </label>
        {#if provider.enabled_for_entity}
          <div class="callback">
            <code class="mono">{callbackUrl(schema.name, provider.name)}</code>
            <CopyButton value={callbackUrl(schema.name, provider.name)} label="Copy callback" />
          </div>
        {/if}
      </div>
    {:else}
      {#if !error}<p class="hint-text">No OAuth providers are enabled.</p>{/if}
    {/each}
  {/if}
  {#if error}<p class="notice bad">{error}</p>{/if}
</div>

<style>
  .entity-oauth {
    display: grid;
    gap: 0.5rem;
  }

  .provider {
    display: grid;
    gap: 0.3rem;
  }

  .callback {
    display: flex;
    align-items: center;
    gap: 0.5rem;
    font-size: 0.8rem;
    min-width: 0;
  }

  .callback code {
    flex: 1;
    word-break: break-all;
  }
</style>
