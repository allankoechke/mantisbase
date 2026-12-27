export type RouteMatch = {
  path: string
  name:
    | 'setup'
    | 'login'
    | 'entities'
    | 'entity'
    | 'entity-settings'
    | 'entity-keys'
    | 'logs'
    | 'files'
    | 'realtime'
    | 'metrics'
    | 'admins'
    | 'admins-keys'
    | 'settings'
    | 'unknown'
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
  if (clean === '/files') return { path: clean, name: 'files', params: {} }
  if (clean === '/realtime') return { path: clean, name: 'realtime', params: {} }
  if (clean === '/metrics') return { path: clean, name: 'metrics', params: {} }
  if (clean === '/logs') return { path: clean, name: 'logs', params: {} }
  if (clean === '/admins') return { path: clean, name: 'admins', params: {} }
  if (clean === '/admins/keys' || clean === '/api-keys') {
    return { path: clean, name: 'admins-keys', params: {} }
  }
  if (clean === '/settings' || clean === '/settings/general') {
    return { path: clean, name: 'settings', params: { section: 'general' } }
  }
  if (clean === '/oauth') return { path: clean, name: 'settings', params: { section: 'oauth' } }
  if (clean === '/backups') return { path: clean, name: 'settings', params: { section: 'backups' } }

  const settingsSection = clean.match(/^\/settings\/(smtp|oauth|backups|updates)$/)
  if (settingsSection) {
    return { path: clean, name: 'settings', params: { section: settingsSection[1] } }
  }

  const entitySettings = clean.match(/^\/entities\/([^/]+)\/settings$/)
  if (entitySettings) {
    return { path: clean, name: 'entity-settings', params: { name: decodeURIComponent(entitySettings[1]) } }
  }

  const entityKeys = clean.match(/^\/entities\/([^/]+)\/keys$/)
  if (entityKeys) {
    return { path: clean, name: 'entity-keys', params: { name: decodeURIComponent(entityKeys[1]) } }
  }

  const record = clean.match(/^\/entities\/([^/]+)\/records\/([^/]+)$/)
  if (record) {
    return {
      path: clean,
      name: 'entity',
      params: { name: decodeURIComponent(record[1]), record: decodeURIComponent(record[2]) },
    }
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

export function recordPath(entity: string, id: unknown): string {
  return `/entities/${encodeURIComponent(entity)}/records/${encodeURIComponent(String(id))}`
}

/** Follow an in-app link without reloading, keeping modified clicks native. */
export function followLink(event: MouseEvent, path: string): void {
  if (event.button !== 0 || event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return
  event.preventDefault()
  navigate(path)
}

export function startRouter(): () => void {
  const onPop = () => notify()
  window.addEventListener('popstate', onPop)
  return () => window.removeEventListener('popstate', onPop)
}
