export class ApiError extends Error {
  status: number
  data: unknown
  payload: unknown
  retryAfter: number | null

  constructor(status: number, message: string, data: unknown = {}, payload: unknown = null, retryAfter: number | null = null) {
    super(message)
    this.name = 'ApiError'
    this.status = status
    this.data = data
    this.payload = payload
    this.retryAfter = retryAfter
  }
}

export type ApiEnvelope<T> = {
  status: number
  error: string
  data: T
}

type RequestOptions = {
  method?: string
  body?: unknown
  headers?: Record<string, string>
  signal?: AbortSignal
  token?: string
  /** Skip the global 401 handler, for calls that manage the session themselves. */
  quietAuth?: boolean
}

let unauthorizedHandler: ((error: ApiError) => void) | null = null

export function setUnauthorizedHandler(handler: ((error: ApiError) => void) | null): void {
  unauthorizedHandler = handler
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null
}

function readErrorMessage(payload: unknown, fallback: string): string {
  if (isRecord(payload) && typeof payload.error === 'string' && payload.error) {
    return payload.error
  }
  return fallback
}

function explainError(status: number, path: string, message: string, retryAfter: number | null): string {
  if (status === 429 && retryAfter !== null && !message.includes('Retry after')) {
    return `${message} Try again in ${retryAfter}s.`
  }
  if (status !== 503) return message
  if (message === 'Resource action temporarily disabled') {
    const flag = path.includes('/sys/settings/')
      ? 'MB_DISABLE_CONFIG_MUTATIONS'
      : path.includes('/sys/admins')
        ? 'MB_DISABLE_ADMIN_MUTATIONS'
        : 'a server environment flag'
    return `This action is disabled on the server by ${flag}.`
  }
  if (message === 'This feature has been disabled.') {
    const setting = path.includes('/schemas') ? 'Disable schema mutations' : 'Disable admin registration'
    return `This action is turned off by the "${setting}" setting.`
  }
  if (message === 'File uploads are disabled.') {
    return 'File uploads are disabled on the server by MB_DISABLE_FILE_UPLOADS.'
  }
  return message
}

export function errorMessage(error: unknown, fallback: string): string {
  if (error instanceof ApiError) return error.message || fallback
  if (error instanceof Error && error.message) return error.message
  return fallback
}

async function parseBody(response: Response): Promise<unknown> {
  if (response.status === 204) {
    return null
  }

  const text = await response.text()
  if (!text) {
    return null
  }

  try {
    return JSON.parse(text) as unknown
  } catch {
    return text
  }
}

export async function apiRequest<T>(path: string, options: RequestOptions = {}): Promise<T> {
  const headers: Record<string, string> = { ...(options.headers ?? {}) }
  if (options.token) {
    headers.Authorization = `Bearer ${options.token}`
  }
  let body: BodyInit | undefined

  if (options.body instanceof FormData) {
    body = options.body
  } else if (options.body !== undefined) {
    headers['Content-Type'] = headers['Content-Type'] ?? 'application/json'
    body = JSON.stringify(options.body)
  }

  const response = await fetch(path, {
    method: options.method ?? 'GET',
    credentials: 'include',
    headers,
    body,
    signal: options.signal,
  })

  const payload = await parseBody(response)

  if (!response.ok) {
    const retryHeader = response.headers.get('Retry-After')
    const retryAfter = retryHeader !== null && Number.isFinite(Number(retryHeader)) ? Number(retryHeader) : null
    const message = readErrorMessage(payload, response.statusText || `Request failed (${response.status})`)
    const error = new ApiError(
      response.status,
      explainError(response.status, path, message, retryAfter),
      isRecord(payload) ? payload.data : payload,
      payload,
      retryAfter,
    )
    if (response.status === 401 && !options.quietAuth && !options.token) {
      unauthorizedHandler?.(error)
    }
    throw error
  }

  if (isRecord(payload) && 'data' in payload) {
    return payload.data as T
  }

  return payload as T
}

export function apiGet<T>(path: string, signal?: AbortSignal): Promise<T> {
  return apiRequest<T>(path, { signal })
}

export function apiPost<T>(path: string, body?: unknown): Promise<T> {
  return apiRequest<T>(path, { method: 'POST', body })
}

export function apiPatch<T>(path: string, body?: unknown): Promise<T> {
  return apiRequest<T>(path, { method: 'PATCH', body })
}

export function apiDelete<T = null>(path: string, body?: unknown): Promise<T> {
  return apiRequest<T>(path, { method: 'DELETE', body })
}

export type HealthStatus = {
  status: string
  reason?: string
}

export async function getHealth(signal?: AbortSignal): Promise<HealthStatus> {
  try {
    return await apiGet<HealthStatus>('/api/v1/health', signal)
  } catch (error) {
    if (error instanceof ApiError && isRecord(error.payload) && typeof error.payload.status === 'string') {
      return {
        status: error.payload.status,
        reason: typeof error.payload.reason === 'string' ? error.payload.reason : undefined,
      }
    }
    throw error
  }
}
