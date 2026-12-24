import { apiGet, apiRequest, ApiError } from './api'

export type AdminUser = {
  id: string
  email: string
}

type AdminList = {
  items?: AdminUser[]
}

export const authState = $state({
  ready: false,
  authenticated: false,
  user: null as AdminUser | null,
})

export async function refreshSession(): Promise<boolean> {
  try {
    const data = await apiGet<AdminList | AdminUser[]>('/api/v1/sys/admins?limit=1')
    const items = Array.isArray(data) ? data : (data.items ?? [])
    authState.authenticated = true
    authState.user = items[0] ?? authState.user
    return true
  } catch (error) {
    authState.authenticated = false
    authState.user = null
    if (!(error instanceof ApiError) || (error.status !== 401 && error.status !== 403)) {
      console.warn(error)
    }
    return false
  } finally {
    authState.ready = true
  }
}

export async function login(identity: string, password: string): Promise<void> {
  const data = await apiRequest<{ token: string; user: AdminUser }>('/api/v1/sys/admins/login', {
    method: 'POST',
    body: { identity, password },
  })
  authState.user = data.user
  const ok = await refreshSession()
  if (!ok) {
    throw new ApiError(401, 'Login succeeded but the session cookie was not established.')
  }
}

export async function logout(): Promise<void> {
  try {
    await apiRequest('/api/v1/sys/admins/logout', { method: 'POST' })
  } finally {
    authState.authenticated = false
    authState.user = null
  }
}
