<script lang="ts">
  import { onMount } from 'svelte'
  import { apiPost, errorMessage } from './api'
  import { authState } from './auth.svelte'
  import CopyButton from './CopyButton.svelte'
  import Drawer from './Drawer.svelte'
  import RealtimeLog from './RealtimeLog.svelte'
  import { channelPath, logEvent, openSse, type LoggedEvent, type RealtimeChannel, type RealtimeStatus, type SseConnection } from './realtime'
  import { formatBytes } from './records'
  import { settingsState } from './schemas.svelte'

  let {
    channel,
    onClose,
    onChange,
  }: {
    channel: RealtimeChannel
    onClose: () => void
    onChange: () => void
  } = $props()

  let payload = $state('{\n  "text": "hello"\n}')
  let error = $state('')
  let notice = $state('')
  let busy = $state(false)
  let status = $state<RealtimeStatus>('connecting')
  let detail = $state('')
  let closedReason = $state('')
  let events = $state<LoggedEvent[]>([])
  let connection: SseConnection | null = null
  let nextId = 0

  const maxPayload = $derived(settingsState.value?.realtimeMaxChannelPayloadBytes ?? 0)
  const owned = $derived(channel.owner_entity === 'mb_admins' && channel.owner_id === authState.user?.id)

  onMount(() => {
    connection = openSse([channel.topic], {
      onStatus: (next, reason) => {
        status = next
        detail = reason
        if (next === 'live') onChange()
      },
      onEvent: (event) => {
        if (event.type !== 'message' && event.type !== 'closed' && event.type !== 'error') return
        nextId += 1
        events = [logEvent(nextId, event), ...events].slice(0, 100)
        if (event.type === 'closed') {
          closedReason = String(event.data.reason ?? 'closed')
          connection?.close()
          status = 'offline'
          detail = ''
          onChange()
        }
      },
    })
    return () => connection?.close()
  })

  async function publish(event: Event) {
    event.preventDefault()
    error = ''
    notice = ''
    let data: unknown
    try {
      data = JSON.parse(payload)
    } catch (err) {
      error = `Invalid JSON: ${errorMessage(err, 'could not parse the payload.')}`
      return
    }
    const size = new TextEncoder().encode(JSON.stringify(data)).length
    if (maxPayload > 0 && size > maxPayload) {
      error = `The payload is ${formatBytes(size)}, above the ${formatBytes(maxPayload)} limit.`
      return
    }
    busy = true
    try {
      const result = await apiPost<{ topic: string; delivered: number }>(channelPath(channel.name), { data })
      notice = `Delivered to ${result.delivered} subscriber${result.delivered === 1 ? '' : 's'}.`
    } catch (err) {
      error = errorMessage(err, 'Could not publish the message.')
    } finally {
      busy = false
    }
  }
</script>

<Drawer title={`Channel ${channel.name}`} open wide {onClose}>
  <div class="sys-page">
    <div class="meta">
      <span class="mono">{channel.topic}</span>
      <CopyButton value={channel.topic} label="Copy topic" />
      <span class="badge">publish: {channel.publish}</span>
      <span class="badge">subscribe: {channel.subscribe}</span>
    </div>
    {#if owned}
      <p class="hint-text">You own this channel. Closing this panel closes the channel if you have no other realtime session open.</p>
    {/if}
    {#if closedReason}<p class="notice bad">This channel was closed ({closedReason}).</p>{/if}

    <form class="form-grid" onsubmit={publish}>
      <label class="stack-label">
        JSON payload
        <textarea class="mono" rows="6" bind:value={payload} spellcheck="false"></textarea>
      </label>
      {#if maxPayload > 0}<p class="hint-text">Up to {formatBytes(maxPayload)} per message.</p>{/if}
      {#if error}<p class="notice bad">{error}</p>{/if}
      {#if notice}<p class="notice">{notice}</p>{/if}
      <div class="dialog-actions">
        <button class="primary" type="submit" disabled={busy || Boolean(closedReason)}>{busy ? 'Publishing…' : 'Publish'}</button>
      </div>
    </form>

    <div class="meta">
      <h3>Live messages</h3>
      <span class={['badge', status === 'live' && 'ok', status === 'offline' && 'bad']} role="status">{status}</span>
      {#if status === 'offline' && !closedReason}
        <button class="ghost" type="button" onclick={() => connection?.reconnect()}>Reconnect</button>
      {/if}
    </div>
    {#if detail}<p class="hint-text">{detail}</p>{/if}
    <RealtimeLog {events} empty="Waiting for messages on this channel…" />
  </div>
</Drawer>

<style>
  .meta {
    display: flex;
    align-items: center;
    gap: 0.5rem;
    flex-wrap: wrap;
  }
</style>
