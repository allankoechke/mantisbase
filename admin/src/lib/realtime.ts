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
