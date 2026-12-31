import { settingsState } from './schemas.svelte'

export type OAuthProvider = {
  id: string
  name: string
  client_id: string
  discovery_url?: string
  scopes?: string
  enabled: boolean
  is_preset: boolean
}

export type EntityProvider = {
  id: string
  name: string
  scopes?: string
  is_preset?: boolean
  enabled_for_entity: boolean
}

export const DEFAULT_SCOPES = 'openid email profile'

export function callbackUrl(entity: string, provider: string): string {
  const domain = (settingsState.value?.siteDomain ?? '').replace(/\/+$/, '')
  const base = domain || `http://${window.location.host}`
  return `${base}/api/v1/auth/${entity || '{entity}'}/oauth/callback/${provider || '{provider}'}`
}
