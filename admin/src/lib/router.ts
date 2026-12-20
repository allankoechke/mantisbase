export type RouteMatch = {
  path: string
  name: 'setup' | 'login' | 'entities' | 'entity' | 'entity-settings' | 'logs' | 'admins' | 'settings' | 'api-keys' | 'oauth' | 'backups' | 'unknown'
  params: Record<string, string>
}

const BASE = import.meta.env.BASE_URL.replace(/\/$/, '')

type Listener = () => void
const listeners = new Set<Listener>()

function notify(): void {
  for (const listener of listeners) {
    listener()
  }
}

export function subscribeRoute(listener: Listener): () => void {
  listeners.add(listener)
  return () => listeners.delete(listener)
}

export function appPath(pathname = window.location.pathname): string {
  if (pathname === BASE || pathname === `${BASE}/`) {
    return '/'
  }
  if (pathname.startsWith(`${BASE}/`)) {
    return pathname.slice(BASE.length) || '/'
  }
  return pathname || '/'
}

export function hrefFor(path: string): string {
  if (path === '/') {
    return `${BASE}/`
  }
  return `${BASE}${path.startsWith('/') ? path : `/${path}`}`
}

export function matchRoute(path = appPath()): RouteMatch {
  const clean = path.replace(/\/+$/, '') || '/'

  if (clean === '/setup') return { path: clean, name: 'setup', params: {} }
  if (clean === '/login') return { path: clean, name: 'login', params: {} }
  if (clean === '/entities') return { path: clean, name: 'entities', params: {} }
  if (clean === '/logs') return { path: clean, name: 'logs', params: {} }
  if (clean === '/admins') return { path: clean, name: 'admins', params: {} }
  if (clean === '/settings') return { path: clean, name: 'settings', params: {} }
  if (clean === '/api-keys') return { path: clean, name: 'api-keys', params: {} }
  if (clean === '/oauth') return { path: clean, name: 'oauth', params: {} }
  if (clean === '/backups') return { path: clean, name: 'backups', params: {} }

  const entitySettings = clean.match(/^\/entities\/([^/]+)\/settings$/)
  if (entitySettings) {
    return { path: clean, name: 'entity-settings', params: { name: decodeURIComponent(entitySettings[1]) } }
  }

  const entity = clean.match(/^\/entities\/([^/]+)$/)
  if (entity) {
    return { path: clean, name: 'entity', params: { name: decodeURIComponent(entity[1]) } }
  }

  return { path: clean, name: 'unknown', params: {} }
}

export function navigate(path: string, replace = false): void {
  const href = hrefFor(path)
  if (replace) {
    history.replaceState({}, '', href)
  } else {
    history.pushState({}, '', href)
  }
  notify()
}

export function startRouter(): () => void {
  const onPop = () => notify()
  window.addEventListener('popstate', onPop)
  return () => window.removeEventListener('popstate', onPop)
}
