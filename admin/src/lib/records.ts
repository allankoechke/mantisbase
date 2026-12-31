import { apiRequest } from './api'
import type { EntitySchema, SchemaField } from './types'

export type RecordRow = Record<string, unknown>

export function entityPath(entity: string, id?: unknown): string {
  const base = `/api/v1/entities/${encodeURIComponent(entity)}`
  return id === undefined ? base : `${base}/${encodeURIComponent(String(id))}`
}

/** Convert a stored UTC timestamp into a datetime-local value. */
export function toDateInput(value: unknown): string {
  if (typeof value !== 'string' || !value) return ''
  const match = value.match(/^(\d{4}-\d{2}-\d{2})(?:[T ](\d{2}:\d{2})(?::(\d{2}))?)?/)
  if (!match) return ''
  return `${match[1]}T${match[2] ?? '00:00'}:${match[3] ?? '00'}`
}

/** datetime-local values may omit seconds, which the API requires. */
export function fromDateInput(value: string): string {
  const match = value.match(/^(\d{4}-\d{2}-\d{2})T(\d{2}:\d{2})(?::(\d{2}))?/)
  if (!match) return value
  return `${match[1]}T${match[2]}:${match[3] ?? '00'}`
}

export function labelField(schema: EntitySchema | null | undefined): SchemaField | undefined {
  const fields = (schema?.fields ?? []).filter((field) => !field.hidden && !field.primary_key && field.type === 'string')
  for (const name of ['name', 'title', 'label', 'email', 'username', 'slug']) {
    const found = fields.find((field) => field.name === name)
    if (found) return found
  }
  return fields.find((field) => !field.system && !field.foreign_key)
}

export function recordLabel(row: RecordRow): string {
  for (const key of ['name', 'title', 'label', 'email', 'username', 'slug']) {
    const value = row[key]
    if (typeof value === 'string' && value) return value
  }
  for (const [key, value] of Object.entries(row)) {
    if (['id', 'created', 'updated'].includes(key)) continue
    if (typeof value === 'string' && value && value !== '********') return value
  }
  return String(row.id ?? '')
}

export function formatValue(value: unknown): string {
  if (value === null || value === undefined || value === '') return '—'
  if (typeof value === 'object') return JSON.stringify(value)
  return String(value)
}

export function formatBytes(bytes: number | null | undefined): string {
  if (bytes === null || bytes === undefined || !Number.isFinite(bytes)) return '—'
  if (bytes < 1024) return `${bytes} B`
  const units = ['KB', 'MB', 'GB', 'TB']
  let value = bytes / 1024
  let unit = 0
  while (value >= 1024 && unit < units.length - 1) {
    value /= 1024
    unit += 1
  }
  return `${value >= 10 ? Math.round(value) : value.toFixed(1)} ${units[unit]}`
}

export function formatDuration(seconds: number | null | undefined): string {
  if (!seconds || !Number.isFinite(seconds) || seconds <= 0) return ''
  if (seconds % 86400 === 0) return `${seconds / 86400}d`
  if (seconds >= 3600) return `${+(seconds / 3600).toFixed(1)}h`
  if (seconds >= 60) return `${+(seconds / 60).toFixed(1)}m`
  return `${seconds}s`
}

export function parseUtc(value: unknown): Date | null {
  if (typeof value !== 'string' || !value) return null
  const iso = value.replace(' ', 'T')
  const date = new Date(/[zZ]|[+-]\d{2}:?\d{2}$/.test(iso) ? iso : `${iso}Z`)
  return Number.isNaN(date.getTime()) ? null : date
}

export type RecordPayload = { json: Record<string, unknown>; files: Record<string, File[]> }

export async function saveRecord(schema: EntitySchema, id: string | null, payload: RecordPayload): Promise<RecordRow> {
  const path = id ? entityPath(schema.name, id) : entityPath(schema.name)
  const method = id ? 'PATCH' : 'POST'
  if (Object.keys(payload.files).length === 0) {
    return apiRequest<RecordRow>(path, { method, body: payload.json })
  }
  const form = new FormData()
  for (const [key, value] of Object.entries(payload.json)) {
    if (value === undefined) continue
    const field = schema.fields?.find((item) => item.name === key.replace(/[+-]$/, ''))
    if (value === null) {
      // The server reads an empty multipart value as null.
      form.append(key, '')
    } else if (field?.type === 'json' || typeof value === 'object') {
      form.append(key, JSON.stringify(value))
    } else {
      form.append(key, String(value))
    }
  }
  for (const [key, list] of Object.entries(payload.files)) {
    for (const file of list) form.append(key, file)
  }
  return apiRequest<RecordRow>(path, { method, body: form })
}
