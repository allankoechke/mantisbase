<script lang="ts">
  import { onMount } from 'svelte'
  import { apiDelete, apiGet, apiPost, errorMessage } from '../lib/api'
  import { authState } from '../lib/auth.svelte'
  import ChannelDrawer from '../lib/ChannelDrawer.svelte'
  import { confirmAction } from '../lib/confirm.svelte'
  import Drawer from '../lib/Drawer.svelte'
  import IconBtn from '../lib/IconBtn.svelte'
  import RealtimeInspector from '../lib/RealtimeInspector.svelte'
  import { CHANNEL_MODES, channelPath, type ChannelMode, type RealtimeChannel } from '../lib/realtime'
  import { followLink, hrefFor, recordPath } from '../lib/router'
  import { loadSchemas, schemaState, settingsState } from '../lib/schemas.svelte'

  let tab = $state<'channels' | 'inspector'>('channels')
  let channels = $state<RealtimeChannel[]>([])
  let loading = $state(true)
  let error = $state('')
  let notice = $state('')
  let search = $state('')
  let selected = $state<RealtimeChannel | null>(null)

  let creating = $state(false)
  let name = $state('')
  let publish = $state<ChannelMode>('auth')
  let subscribe = $state<ChannelMode>('auth')
  let createError = $state('')
  let busy = $state(false)

  const maxChannels = $derived(settingsState.value?.realtimeMaxChannels ?? 0)
  const maxName = $derived(settingsState.value?.realtimeMaxChannelNameLength ?? 0)
  const maxSubscribers = $derived(settingsState.value?.realtimeMaxChannelSubscribers ?? 0)
  const full = $derived(maxChannels > 0 && channels.length >= maxChannels)
  const visible = $derived.by(() => {
    const term = search.trim().toLowerCase()
    if (!term) return channels
    return channels.filter((channel) =>
      [channel.topic, channel.owner_entity, channel.owner_id, channel.publish, channel.subscribe].some((value) =>
        value.toLowerCase().includes(term),
      ),
    )
  })
  const suggestions = $derived([
    ...schemaState.items
      .filter((item) => item.schema.type !== 'view' && item.schema.has_api !== false)
      .map((item) => item.schema.name),
    ...channels.map((channel) => channel.topic),
  ])

  async function load() {
    try {
      channels = await apiGet<RealtimeChannel[]>(channelPath())
      error = ''
    } catch (err) {
      error = errorMessage(err, 'Could not load channels.')
    } finally {
      loading = false
    }
  }

  onMount(() => {
    void load()
    void loadSchemas().catch(() => {})
    const timer = setInterval(() => {
      if (!document.hidden) void load()
    }, 10_000)
    return () => clearInterval(timer)
  })

  function ownerPath(channel: RealtimeChannel): string {
    return channel.owner_entity === 'mb_admins' ? '/admins' : recordPath(channel.owner_entity, channel.owner_id)
  }

  function openCreate() {
    name = ''
    publish = 'auth'
    subscribe = 'auth'
    createError = ''
    creating = true
  }

  async function create(event: Event) {
    event.preventDefault()
    createError = ''
    const value = name.trim()
    if (!/^[A-Za-z0-9_-]+$/.test(value)) {
      createError = 'Use only letters, digits, underscores, and hyphens.'
      return
    }
    if (maxName > 0 && value.length > maxName) {
      createError = `Channel names can have at most ${maxName} characters.`
      return
    }
    busy = true
    try {
      await apiPost(channelPath(), { name: value, publish, subscribe })
      creating = false
      notice = `Created ch:${value}.`
      await load()
    } catch (err) {
      createError = errorMessage(err, 'Could not create the channel.')
    } finally {
      busy = false
    }
  }

  async function remove(channel: RealtimeChannel) {
    const ok = await confirmAction(`${channel.topic} will be closed for all of its subscribers.`, {
      title: 'Delete channel?',
      confirmLabel: 'Delete',
    })
    if (!ok) return
    notice = ''
    try {
      await apiDelete(channelPath(channel.name))
      notice = `Deleted ${channel.topic}.`
      await load()
    } catch (err) {
      error = errorMessage(err, 'Could not delete the channel.')
    }
  }

  function closeChannel() {
    selected = null
    setTimeout(() => void load(), 1500)
  }
</script>

<section class="sys-page">
  <div class="tabs-bar">
    <button class={['ghost', tab === 'channels' && 'tab-active']} type="button" aria-pressed={tab === 'channels'} onclick={() => (tab = 'channels')}>
      Channels
    </button>
    <button class={['ghost', tab === 'inspector' && 'tab-active']} type="button" aria-pressed={tab === 'inspector'} onclick={() => (tab = 'inspector')}>
      Inspector
    </button>
  </div>

  <div class="sys-page" hidden={tab !== 'channels'}>
    <div class="toolbar">
      <input class="search" type="search" placeholder="Search channels" aria-label="Search channels" bind:value={search} />
      <span class={['badge', full && 'bad']} title="realtimeMaxChannels">
        {channels.length}{maxChannels > 0 ? ` of ${maxChannels}` : ''} channels in use
      </span>
      <span class="spacer"></span>
      <IconBtn icon="reload" label="Reload" onclick={load} />
      <button class="primary" type="button" disabled={full} title={full ? 'The channel limit is reached.' : undefined} onclick={openCreate}>
        New channel
      </button>
    </div>
    <p class="hint-text">
      Channels are kept in memory and are lost on restart. A channel closes when its owner's last realtime session disconnects.
    </p>

    {#if error}<p class="notice bad">{error}</p>{/if}
    {#if notice}<p class="notice">{notice}</p>{/if}

    {#if loading}
      <p class="muted">Loading channels…</p>
    {:else}
      <div class="table-card">
        <table>
          <thead>
            <tr>
              <th>Channel</th>
              <th>Owner</th>
              <th>Publish</th>
              <th>Subscribe</th>
              <th>Subscribers</th>
              <th class="row-actions">Actions</th>
            </tr>
          </thead>
          <tbody>
            {#each visible as channel (channel.name)}
              {@render row(channel, ownerPath(channel))}
            {:else}
              <tr><td colspan="6">{channels.length ? 'No channels match this search.' : 'No channels are open.'}</td></tr>
            {/each}
          </tbody>
        </table>
      </div>
    {/if}
  </div>

  <div hidden={tab !== 'inspector'}>
    <RealtimeInspector {suggestions} />
  </div>

  <Drawer title="New channel" open={creating} onClose={() => (creating = false)}>
    <form class="form-grid" onsubmit={create}>
      <label class="stack-label">
        Name
        <input type="text" required maxlength={maxName || undefined} placeholder="room" bind:value={name} />
      </label>
      <p class="hint-text">Letters, digits, underscores, and hyphens. Clients subscribe to <code>ch:{name.trim() || 'name'}</code>.</p>
      <div class="form-row">
        <label class="stack-label">
          Who can publish
          <select bind:value={publish}>
            {#each CHANNEL_MODES as mode (mode.value)}<option value={mode.value}>{mode.label}</option>{/each}
          </select>
        </label>
        <label class="stack-label">
          Who can subscribe
          <select bind:value={subscribe}>
            {#each CHANNEL_MODES as mode (mode.value)}<option value={mode.value}>{mode.label}</option>{/each}
          </select>
        </label>
      </div>
      <p class="hint-text">You own this channel. It closes when your last realtime session disconnects.</p>
      {#if createError}<p class="notice bad">{createError}</p>{/if}
      <div class="dialog-actions">
        <button class="ghost" type="button" onclick={() => (creating = false)}>Cancel</button>
        <button class="primary" type="submit" disabled={busy}>{busy ? 'Creating…' : 'Create channel'}</button>
      </div>
    </form>
  </Drawer>

  {#if selected}
    <ChannelDrawer channel={selected} onClose={closeChannel} onChange={() => void load()} />
  {/if}
</section>

{#snippet row(channel: RealtimeChannel, ownerLink: string)}
  <tr>
    <td class="mono">{channel.topic}</td>
    <td>
      <span class="owner">
        <span>{channel.owner_entity}</span>
        <a class="link mono" href={hrefFor(ownerLink)} onclick={(event) => followLink(event, ownerLink)}>
          {channel.owner_entity === 'mb_admins' && channel.owner_id === authState.user?.id ? 'you' : channel.owner_id}
        </a>
      </span>
    </td>
    <td><span class="badge">{channel.publish}</span></td>
    <td><span class="badge">{channel.subscribe}</span></td>
    <td>{channel.subscribers}{maxSubscribers > 0 ? ` / ${maxSubscribers}` : ''}</td>
    <td class="row-actions">
      <button class="ghost" type="button" onclick={() => (selected = channel)}>Open</button>
      <IconBtn icon="delete" label="Delete" tone="delete" onclick={() => remove(channel)} />
    </td>
  </tr>
{/snippet}

<style>
  [hidden] {
    display: none;
  }

  .tab-active {
    border-color: var(--mb-accent);
    background: color-mix(in srgb, var(--mb-accent) 14%, transparent);
  }

  .toolbar {
    align-items: center;
  }

  .spacer {
    flex: 1;
  }

  .owner {
    display: grid;
    font-size: 0.85rem;
  }
</style>
