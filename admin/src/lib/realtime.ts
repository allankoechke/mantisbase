export type DeniedTopic = { topic: string; reason: string; status: number }

export type RealtimeStatus = 'connecting' | 'live' | 'reconnecting' | 'offline'

export type RealtimeEvent = { type: string; data: Record<string, unknown> }

export type RealtimeHandlers = {
  onStatus?: (status: RealtimeStatus, detail: string) => void
  onEvent?: (event: RealtimeEvent) => void
  onReconnect?: () => void
}

const SSE_EVENTS = ['connected', 'ping', 'change', 'message', 'closed']
const MAX_FAILURES = 6

export function parseEventData(raw: unknown): Record<string, unknown> {
  if (typeof raw !== 'string') return {}
  try {
    const parsed = JSON.parse(raw) as unknown
    return parsed && typeof parsed === 'object' && !Array.isArray(parsed)
      ? (parsed as Record<string, unknown>)
      : { value: parsed }
  } catch {
    return { value: raw }
  }
}

export function deniedTopics(data: Record<string, unknown>): DeniedTopic[] {
  return Array.isArray(data.denied) ? (data.denied as DeniedTopic[]) : []
}

export function describeRealtimeError(data: Record<string, unknown>): string {
  const reason = String(data.reason ?? data.message ?? data.error ?? 'Realtime error')
  return reason === 'token_expired' ? 'The session behind this connection expired.' : reason
}

export type SseConnection = {
  clientId: () => string
  setTopics: (topics: string[]) => void
  reconnect: () => void
  close: () => void
}

/** SSE stream that reconnects after idle closure and reports its state. */
export function openSse(initialTopics: string[], handlers: RealtimeHandlers): SseConnection {
  let topics = initialTopics
  let source: EventSource | null = null
  let clientId = ''
  let timer: ReturnType<typeof setTimeout> | undefined
  let failures = 0
  let connectedBefore = false
  let closed = false

  const status = (next: RealtimeStatus, detail = '') => handlers.onStatus?.(next, detail)

  function drop() {
    clearTimeout(timer)
    source?.close()
    source = null
    clientId = ''
  }

  function schedule(detail: string) {
    drop()
    if (closed) return
    failures += 1
    if (failures > MAX_FAILURES) {
      status('offline', detail)
      return
    }
    status('reconnecting', detail)
    timer = setTimeout(connect, Math.min(1000 * 2 ** (failures - 1), 30_000))
  }

  function connect() {
    drop()
    if (closed) return
    if (!connectedBefore && failures === 0) status('connecting')
    const query = topics.length > 0 ? `?topics=${encodeURIComponent(topics.join(','))}` : ''
    const current = new EventSource(`/api/v1/realtime${query}`, { withCredentials: true })
    source = current

    for (const type of SSE_EVENTS) {
      current.addEventListener(type, (event) => {
        if (source !== current) return
        const data = parseEventData((event as MessageEvent).data)
        if (type === 'connected') {
          clientId = String(data.client_id ?? '')
          const denied = deniedTopics(data)
          const granted = Array.isArray(data.topics) ? data.topics.length : 0
          failures = 0
          if (denied.length > 0 && granted === 0) {
            handlers.onEvent?.({ type, data })
            drop()
            status('offline', denied[0].reason || 'Subscription denied.')
            return
          }
          status('live')
          if (connectedBefore) handlers.onReconnect?.()
          connectedBefore = true
        }
        handlers.onEvent?.({ type, data })
      })
    }

    current.addEventListener('error', (event) => {
      if (source !== current) return
      if (event instanceof MessageEvent) {
        const data = parseEventData(event.data)
        handlers.onEvent?.({ type: 'error', data })
        schedule(describeRealtimeError(data))
        return
      }
      schedule(connectedBefore ? 'Connection closed.' : 'Could not connect to realtime.')
    })
  }

  connect()

  return {
    clientId: () => clientId,
    setTopics: (next) => {
      topics = next
    },
    reconnect: () => {
      failures = 0
      status('connecting')
      connect()
    },
    close: () => {
      closed = true
      drop()
    },
  }
}

export type TopicUpdate = { client_id: string; topics: string[]; denied: DeniedTopic[] }

export type ChannelMode = 'public' | 'auth' | 'owner'

export const CHANNEL_MODES: { value: ChannelMode; label: string }[] = [
  { value: 'public', label: 'Public (anyone)' },
  { value: 'auth', label: 'Authenticated users' },
  { value: 'owner', label: 'Owner and admins' },
]

export type RealtimeChannel = {
  name: string
  topic: string
  owner_entity: string
  owner_id: string
  publish: ChannelMode
  subscribe: ChannelMode
  subscribers: number
}

export function channelPath(name = ''): string {
  return name ? `/api/v1/realtime/channels/${encodeURIComponent(name)}` : '/api/v1/realtime/channels'
}

export function grantedTopics(data: Record<string, unknown>): string[] {
  return Array.isArray(data.topics) ? data.topics.map(String) : []
}

export type WsConnection = {
  clientId: () => string
  subscribe: (topics: string[]) => void
  reconnect: () => void
  close: () => void
}

/** WebSocket stream that restores its topics after reconnecting. */
export function openWebSocket(initialTopics: string[], handlers: RealtimeHandlers): WsConnection {
  let topics = initialTopics
  let socket: WebSocket | null = null
  let clientId = ''
  let timer: ReturnType<typeof setTimeout> | undefined
  let failures = 0
  let connectedBefore = false
  let closed = false
  let lastError = ''

  const status = (next: RealtimeStatus, detail = '') => handlers.onStatus?.(next, detail)

  function drop() {
    clearTimeout(timer)
    const current = socket
    socket = null
    current?.close()
    clientId = ''
  }

  function send(next: string[]) {
    if (socket?.readyState === WebSocket.OPEN && clientId) {
      socket.send(JSON.stringify({ type: 'subscribe', topics: next }))
    }
  }

  function connect() {
    drop()
    if (closed) return
    lastError = ''
    if (!connectedBefore && failures === 0) status('connecting')
    const scheme = window.location.protocol === 'https:' ? 'wss' : 'ws'
    const current = new WebSocket(`${scheme}://${window.location.host}/api/v1/realtime/ws`)
    socket = current

    current.onmessage = (message) => {
      if (socket !== current) return
      const data = parseEventData(message.data)
      const type = String(data.type ?? 'message')
      if (type === 'connected') {
        clientId = String(data.client_id ?? '')
        failures = 0
        status('live')
        if (connectedBefore) handlers.onReconnect?.()
        connectedBefore = true
        if (topics.length > 0) send(topics)
      } else if (type === 'subscribed') {
        topics = grantedTopics(data)
      } else if (type === 'error') {
        lastError = describeRealtimeError(data)
      }
      handlers.onEvent?.({ type, data })
    }

    current.onclose = (event) => {
      if (socket !== current) return
      const detail = event.reason || lastError || (connectedBefore ? 'Connection closed.' : 'Could not connect over WebSocket.')
      drop()
      if (closed) return
      failures += 1
      if (failures > MAX_FAILURES || event.reason === 'WebSocket is disabled') {
        status('offline', detail)
        return
      }
      status('reconnecting', detail)
      timer = setTimeout(connect, Math.min(1000 * 2 ** (failures - 1), 30_000))
    }
  }

  connect()

  return {
    clientId: () => clientId,
    subscribe: (next) => {
      topics = next
      send(next)
    },
    reconnect: () => {
      failures = 0
      status('connecting')
      connect()
    },
    close: () => {
      closed = true
      drop()
    },
  }
}

export type LoggedEvent = { id: number; at: string; type: string; data: Record<string, unknown> }

export function logEvent(id: number, event: RealtimeEvent): LoggedEvent {
  return { id, at: new Date().toLocaleTimeString(), type: event.type, data: event.data }
}

export function eventSummary(event: LoggedEvent): string {
  const { data, type } = event
  if (type === 'change') return `${data.action} ${data.entity} ${data.row_id}`
  if (type === 'message' || type === 'channel.message') return `${data.topic}: ${JSON.stringify(data.data)}`
  if (type === 'closed' || type === 'channel.closed') return `${data.topic} closed (${data.reason})`
  if (type === 'error') return describeRealtimeError(data)
  if (type === 'connected') return String(data.client_id ?? '')
  if (type === 'subscribed') return grantedTopics(data).join(', ') || 'No topics'
  return JSON.stringify(data)
}
