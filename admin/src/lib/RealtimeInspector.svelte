<script lang="ts">
  import { onDestroy } from 'svelte'
  import { apiPost, errorMessage } from './api'
  import CopyButton from './CopyButton.svelte'
  import RealtimeLog from './RealtimeLog.svelte'
  import {
    deniedTopics,
    grantedTopics,
    logEvent,
    openSse,
    openWebSocket,
    type DeniedTopic,
    type LoggedEvent,
    type RealtimeEvent,
    type RealtimeHandlers,
    type RealtimeStatus,
    type SseConnection,
    type TopicUpdate,
    type WsConnection,
  } from './realtime'
  import { settingsState } from './schemas.svelte'

  let { suggestions = [] }: { suggestions?: string[] } = $props()

  const MAX_EVENTS = 200

  let transport = $state<'sse' | 'ws'>('sse')
  let active = $state(false)
  let status = $state<RealtimeStatus>('offline')
  let detail = $state('')
  let clientId = $state('')
  let wanted = $state<string[]>([])
  let granted = $state<string[]>([])
  let denied = $state<DeniedTopic[]>([])
  let input = $state('')
  let error = $state('')
  let busy = $state(false)
  let events = $state<LoggedEvent[]>([])
  let showPings = $state(false)
  let paused = $state(false)

  let sse: SseConnection | null = null
  let ws: WsConnection | null = null
  let nextId = 0

  const maxTopics = $derived(settingsState.value?.realtimeMaxTopicsPerSession ?? 0)
  const visible = $derived(showPings ? events : events.filter((event) => event.type !== 'ping'))

  function record(event: RealtimeEvent) {
    if (paused) return
    nextId += 1
    events = [logEvent(nextId, event), ...events].slice(0, MAX_EVENTS)
  }

  function apply(data: Record<string, unknown>) {
    granted = grantedTopics(data)
    denied = deniedTopics(data)
    wanted = granted
    sse?.setTopics(granted)
  }

  async function updateSse(topics: string[]): Promise<boolean> {
    const connection = sse
    const id = connection?.clientId()
    if (!connection || !id) return false
    busy = true
    error = ''
    try {
      const result = await apiPost<TopicUpdate>('/api/v1/realtime', { client_id: id, topics })
      if (sse !== connection || connection.clientId() !== id) return false
      apply(result)
      record({ type: 'subscribed', data: result })
      return true
    } catch (err) {
      if (sse !== connection) return false
      error = errorMessage(err, 'Could not update topics.')
      wanted = granted
      return false
    } finally {
      busy = false
    }
  }

  const handlers: RealtimeHandlers = {
    onStatus: (next, reason) => {
      status = next
      detail = reason
      if (next !== 'live') clientId = ''
    },
    onEvent: (event) => {
      record(event)
      if (event.type === 'connected') {
        clientId = String(event.data.client_id ?? '')
        if (sse) {
          granted = grantedTopics(event.data)
          denied = deniedTopics(event.data)
          if (wanted.length > 0 && granted.length === 0 && denied.length === 0) void updateSse(wanted)
          else wanted = granted
        }
      } else if (event.type === 'subscribed') {
        apply(event.data)
      } else if (event.type === 'closed' || event.type === 'channel.closed') {
        const topic = String(event.data.topic ?? '')
        granted = granted.filter((item) => item !== topic)
        wanted = wanted.filter((item) => item !== topic)
        sse?.setTopics(granted)
      } else if (event.type === 'error' && ws) {
        wanted = granted
      }
    },
  }

  function connect() {
    disconnect()
    error = ''
    granted = []
    denied = []
    active = true
    if (transport === 'ws') ws = openWebSocket(wanted, handlers)
    else sse = openSse([], handlers)
  }

  function disconnect() {
    sse?.close()
    ws?.close()
    sse = null
    ws = null
    active = false
    status = 'offline'
    detail = ''
    clientId = ''
    granted = []
    denied = []
  }

  function reconnect() {
    error = ''
    if (sse) {
      sse.setTopics([])
      sse.reconnect()
    }
    ws?.reconnect()
  }

  async function setTopics(next: string[]): Promise<boolean> {
    error = ''
    if (maxTopics > 0 && next.length > maxTopics) {
      error = `A session can subscribe to at most ${maxTopics} topics.`
      return false
    }
    wanted = next
    if (ws) ws.subscribe(next)
    else if (sse && status === 'live') return updateSse(next)
    else sse?.setTopics(next)
    return true
  }

  async function addTopics(event: Event) {
    event.preventDefault()
    const added = input.split(/[\s,]+/).filter(Boolean)
    if (added.length === 0) return
    if (await setTopics([...new Set([...wanted, ...added])])) input = ''
  }

  function removeTopic(topic: string) {
    void setTopics(wanted.filter((item) => item !== topic))
  }

  onDestroy(disconnect)
</script>

<div class="sys-page">
  <div class="card pad panel">
    <div class="toolbar">
      <label class="stack-label">
        Transport
        <select bind:value={transport} disabled={active}>
          <option value="sse">Server-Sent Events</option>
          <option value="ws">WebSocket</option>
        </select>
      </label>
      {#if active}
        {#if status === 'offline'}
          <button class="primary" type="button" onclick={reconnect}>Reconnect</button>
        {/if}
        <button class="ghost" type="button" onclick={disconnect}>Disconnect</button>
      {:else}
        <button class="primary" type="button" onclick={connect}>Connect</button>
      {/if}
      <span class={['badge', status === 'live' && 'ok', active && status === 'offline' && 'bad']} role="status">
        {active ? status : 'disconnected'}
      </span>
      {#if clientId}
        <span class="mono">{clientId}</span>
        <CopyButton value={clientId} label="Copy client ID" />
      {/if}
    </div>
    {#if detail}<p class="hint-text">{detail}</p>{/if}

    <form class="toolbar" onsubmit={addTopics}>
      <label class="stack-label grow">
        Topics
        <input type="text" list="realtime-topics" placeholder="posts, posts:<id>, ch:room" bind:value={input} />
        <datalist id="realtime-topics">
          {#each suggestions.filter((topic) => !wanted.includes(topic)) as topic (topic)}
            <option value={topic}></option>
          {/each}
        </datalist>
      </label>
      <button class="ghost" type="submit" disabled={busy || !input.trim()}>Add topic</button>
      {#if wanted.length > 0}
        <button class="ghost" type="button" disabled={busy} onclick={() => void setTopics([])}>Clear topics</button>
      {/if}
    </form>
    <p class="hint-text">
      Use an entity name, <code>entity:id</code>, or <code>ch:channel</code>.
      {#if transport === 'sse'}
        Topics are updated with <code>POST /api/v1/realtime</code>.
      {:else}
        Topics are updated with a WebSocket <code>subscribe</code> message.
      {/if}
      {#if maxTopics > 0}Up to {maxTopics} topics per session.{/if}
      Sessions without topics close after 60 seconds.
    </p>
    {#if error}<p class="notice bad">{error}</p>{/if}

    {#if wanted.length > 0}
      <ul class="topics" aria-label="Subscribed topics">
        {#each wanted as topic (topic)}
          <li class={['topic', granted.includes(topic) && 'granted']}>
            <span class="mono">{topic}</span>
            <button type="button" aria-label={`Remove ${topic}`} disabled={busy} onclick={() => removeTopic(topic)}>×</button>
          </li>
        {/each}
      </ul>
    {/if}

    {#if denied.length > 0}
      <div class="notice bad">
        <strong>Denied topics</strong>
        <ul class="denied">
          {#each denied as item, index (index)}
            <li><span class="mono">{item.topic}</span>: {item.reason} ({item.status})</li>
          {/each}
        </ul>
      </div>
    {/if}
  </div>

  <div class="toolbar">
    <h3>Events</h3>
    <span class="muted">{visible.length}</span>
    <span class="spacer"></span>
    <label class="check"><input type="checkbox" bind:checked={showPings} /> Show pings</label>
    <label class="check"><input type="checkbox" bind:checked={paused} /> Pause</label>
    <button class="ghost" type="button" disabled={events.length === 0} onclick={() => (events = [])}>Clear</button>
  </div>
  <RealtimeLog events={visible} empty={active ? 'Waiting for events…' : 'Connect to watch realtime events.'} />
</div>

<style>
  .panel {
    display: grid;
    gap: 0.75rem;
  }

  .toolbar {
    align-items: center;
  }

  form.toolbar {
    align-items: flex-end;
  }

  .spacer {
    flex: 1;
  }

  .topics {
    list-style: none;
    margin: 0;
    padding: 0;
    display: flex;
    flex-wrap: wrap;
    gap: 0.4rem;
  }

  .topic {
    display: inline-flex;
    align-items: center;
    gap: 0.3rem;
    border: 1px dashed var(--mb-border);
    border-radius: 999px;
    padding: 0.15rem 0.3rem 0.15rem 0.65rem;
    font-size: 0.85rem;
  }

  .topic.granted {
    border-style: solid;
    border-color: var(--mb-ok);
  }

  .topic button {
    border: 0;
    background: none;
    color: var(--mb-muted);
    cursor: pointer;
    font-size: 1rem;
    line-height: 1;
  }

  .denied {
    margin: 0.3rem 0 0;
    padding-left: 1.1rem;
  }
</style>
