import { apiGet } from './api'
import { entityPath, fromDateInput, parseUtc, recordLabel, type RecordRow } from './records'
import type { ListPage } from './types'

export const ADMIN_ENTITY = 'mb_admins'

export type ApiKey = {
  id: string
  label: string
  entity_name?: string
  user_id?: string
  permissions?: unknown[]
  created?: string
  last_used?: string | null
  expires_at?: string | null
  key?: string
}

export type KeyOwner = { id: string; email: string }

export function keysPath(entity: string, id?: string): string {
  const base = entity === ADMIN_ENTITY ? '/api/v1/sys/api-keys' : `/api/v1/auth/${encodeURIComponent(entity)}/api-keys`
  return id ? `${base}/${encodeURIComponent(id)}` : base
}

export function expiryValue(input: string): string {
  return input ? fromDateInput(input).replace('T', ' ') : ''
}

export function expiryStatus(value: string | null | undefined, now = Date.now()): { label: string; tone: '' | 'ok' | 'bad' } {
  if (!value) return { label: 'Never expires', tone: '' }
  const date = parseUtc(value)
  if (!date) return { label: 'Unknown', tone: '' }
  const left = date.getTime() - now
  if (left <= 0) return { label: 'Expired', tone: 'bad' }
  const days = left >= 86_400_000 ? Math.round(left / 86_400_000) : 0
  if (days >= 1) return { label: `${days}d left`, tone: days < 7 ? '' : 'ok' }
  const hours = Math.floor(left / 3_600_000)
  return { label: hours >= 1 ? `${hours}h left` : `${Math.max(1, Math.floor(left / 60_000))}m left`, tone: '' }
}

export async function loadAllAdmins(): Promise<KeyOwner[]> {
  const admins: KeyOwner[] = []
  let after = ''
  for (;;) {
    const params = new URLSearchParams({ limit: '500', fields: 'id,email', sort: 'email:asc' })
    if (after) params.set('after', after)
    const page = await apiGet<ListPage<KeyOwner>>(`/api/v1/sys/admins?${params}`)
    admins.push(...page.items)
    if (!page.has_more || !page.cursor || page.cursor === after) return admins
    after = page.cursor
  }
}

export async function ownerLabels(entity: string, ids: string[]): Promise<Record<string, string>> {
  const labels: Record<string, string> = {}
  if (entity === ADMIN_ENTITY) {
    for (const admin of await loadAllAdmins()) labels[admin.id] = admin.email
    return labels
  }
  const unique = [...new Set(ids.filter(Boolean))]
  for (let start = 0; start < unique.length; start += 100) {
    const chunk = unique.slice(start, start + 100)
    const params = new URLSearchParams({ limit: '100', filter: JSON.stringify({ id: { in: chunk } }) })
    const page = await apiGet<ListPage<RecordRow>>(`${entityPath(entity)}?${params}`)
    for (const row of page.items) {
      labels[String(row.id)] = typeof row.email === 'string' && row.email ? row.email : recordLabel(row)
    }
  }
  return labels
}
