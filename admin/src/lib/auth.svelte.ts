import { apiRequest, ApiError, setUnauthorizedHandler } from './api'

export type AdminUser = {
  id: string
  email: string
  avatar_url?: string | null
}

type SessionReply = { token: string; user: AdminUser }

type StoredSession = {
  id: string
  expiresAt: number
  timeout: number
}

const STORAGE_KEY = 'mb-admin-session'
const DEFAULT_TIMEOUT = 3600

export const authState = $state({
  ready: false,
  authenticated: false,
  user: null as AdminUser | null,
})

let renewTimer: ReturnType<typeof setTimeout> | null = null
let renewing: Promise<AdminUser> | null = null

function readStored(): StoredSession | null {
  try {
    const parsed = JSON.parse(localStorage.getItem(STORAGE_KEY) ?? 'null') as StoredSession | null
    return parsed && typeof parsed.id === 'string' ? parsed : null
  } catch {
    return null
  }
}

function writeStored(session: StoredSession | null): void {
  try {
    if (session) localStorage.setItem(STORAGE_KEY, JSON.stringify(session))
    else localStorage.removeItem(STORAGE_KEY)
  } catch {
    // The session still works for this tab without storage.
  }
}

async function sessionTimeout(): Promise<number> {
  try {
    const config = await apiRequest<{ adminSessionTimeout?: number }>('/api/v1/sys/settings/config', {
      quietAuth: true,
    })
    return config.adminSessionTimeout && config.adminSessionTimeout > 0 ? config.adminSessionTimeout : DEFAULT_TIMEOUT
  } catch {
    return DEFAULT_TIMEOUT
  }
}

async function remember(user: AdminUser): Promise<void> {
  const timeout = await sessionTimeout()
  writeStored({ id: user.id, timeout, expiresAt: Date.now() + timeout * 1000 })
  authState.user = user
  authState.authenticated = true
  scheduleRenewal()
}

function clearSession(): void {
  if (renewTimer) clearTimeout(renewTimer)
  renewTimer = null
  writeStored(null)
  authState.authenticated = false
  authState.user = null
}

function scheduleRenewal(): void {
  if (renewTimer) clearTimeout(renewTimer)
  renewTimer = null
  const stored = readStored()
  if (!stored) return
  const lead = Math.min(5 * 60_000, (stored.timeout * 1000) / 4)
  const delay = Math.max(1_000, stored.expiresAt - lead - Date.now())
  renewTimer = setTimeout(() => {
    void renewSession().catch((error) => {
      if (error instanceof ApiError && error.status === 401) clearSession()
      else console.warn(error)
    })
  }, Math.min(delay, 2_000_000_000))
}

async function withLock<T>(task: () => Promise<T>): Promise<T> {
  if (typeof navigator !== 'undefined' && navigator.locks) {
    return navigator.locks.request('mb-admin-refresh', task) as Promise<T>
  }
  return task()
}

/** Rotate the admin session. Only one tab refreshes at a time because refresh invalidates the old session. */
export function renewSession(): Promise<AdminUser> {
  if (renewing) return renewing
  const before = readStored()?.expiresAt
  renewing = withLock(async () => {
    const current = readStored()
    if (current && current.expiresAt !== before) {
      const user = await apiRequest<AdminUser>(`/api/v1/sys/admins/${encodeURIComponent(current.id)}`, {
        quietAuth: true,
      })
      authState.user = user
      authState.authenticated = true
      scheduleRenewal()
      return user
    }
    const data = await apiRequest<SessionReply>('/api/v1/sys/admins/refresh', { method: 'POST', quietAuth: true })
    if (!current) {
      // The refresh route accepts any entity session, so confirm this one is an admin.
      await apiRequest<AdminUser>(`/api/v1/sys/admins/${encodeURIComponent(data.user.id)}`, { quietAuth: true })
    }
    await remember(data.user)
    return data.user
  }).finally(() => {
    renewing = null
  })
  return renewing
}

setUnauthorizedHandler(() => {
  if (!authState.authenticated) return
  // Another tab may have rotated the session while this request was in flight.
  const stored = readStored()
  if (!stored) {
    clearSession()
    return
  }
  apiRequest<AdminUser>(`/api/v1/sys/admins/${encodeURIComponent(stored.id)}`, { quietAuth: true }).catch((error) => {
    if (error instanceof ApiError && (error.status === 401 || error.status === 403)) clearSession()
  })
})

export async function refreshSession(): Promise<boolean> {
  try {
    const stored = readStored()
    if (stored) {
      try {
        authState.user = await apiRequest<AdminUser>(`/api/v1/sys/admins/${encodeURIComponent(stored.id)}`, {
          quietAuth: true,
        })
        authState.authenticated = true
        scheduleRenewal()
        return true
      } catch (error) {
        if (!(error instanceof ApiError) || error.status !== 404) throw error
      }
    }
    await renewSession()
    return true
  } catch (error) {
    clearSession()
    if (!(error instanceof ApiError) || (error.status !== 401 && error.status !== 403)) {
      console.warn(error)
    }
    return false
  } finally {
    authState.ready = true
  }
}

export async function login(identity: string, password: string): Promise<void> {
  const data = await apiRequest<SessionReply>('/api/v1/sys/admins/login', {
    method: 'POST',
    body: { identity, password },
    quietAuth: true,
  })
  try {
    await apiRequest<AdminUser>(`/api/v1/sys/admins/${encodeURIComponent(data.user.id)}`, { quietAuth: true })
  } catch {
    throw new ApiError(401, 'Login succeeded but the session cookie was not established.')
  }
  await remember(data.user)
  authState.ready = true
}

export async function logout(): Promise<void> {
  try {
    await apiRequest('/api/v1/sys/admins/logout', { method: 'POST', quietAuth: true })
  } catch {
    // Clear the local session even when the server already dropped it.
  } finally {
    clearSession()
  }
}
