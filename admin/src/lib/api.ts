export class ApiError extends Error {
  status: number
  data: unknown

  constructor(status: number, message: string, data: unknown = {}) {
    super(message)
    this.name = 'ApiError'
    this.status = status
    this.data = data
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
    const error = new ApiError(
      response.status,
      readErrorMessage(payload, response.statusText || `Request failed (${response.status})`),
      isRecord(payload) ? payload.data : payload,
    )
    if (response.status === 401) {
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

export function getHealth(signal?: AbortSignal): Promise<HealthStatus> {
  return apiGet<HealthStatus>('/api/v1/health', signal)
}
