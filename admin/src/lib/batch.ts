import { ApiError, apiRequest, errorMessage } from './api'
import type { RecordRow } from './records'
import { isWritableField, type EntitySchema, type SchemaField } from './types'

export const BATCH_SIZE = 100

export type BatchItem = {
  index: number
  status: number
  error: string
  id?: string
  data?: RecordRow
}

export type BatchResult = { items: BatchItem[]; ok: number; failed: number }

type RawBatch = { items: Omit<BatchItem, 'index'>[]; ok: number; failed: number }

function isRawBatch(value: unknown): value is RawBatch {
  return Boolean(value && typeof value === 'object' && Array.isArray((value as RawBatch).items))
}

export function batchPath(entity: string): string {
  return `/api/v1/batch/entities/${encodeURIComponent(entity)}`
}

export function isFileField(field: SchemaField): boolean {
  return field.type === 'file' || field.type === 'files'
}

export function batchFields(schema: EntitySchema): SchemaField[] {
  return (schema.fields ?? []).filter((field) => isWritableField(field) && !isFileField(field))
}

/** Run a batch in chunks and collect per-item results, including all-failed responses. */
export async function runBatch(
  entity: string,
  method: 'POST' | 'PATCH' | 'DELETE',
  items: unknown[],
  onProgress?: (done: number) => void,
): Promise<BatchResult> {
  const result: BatchResult = { items: [], ok: 0, failed: 0 }
  for (let start = 0; start < items.length; start += BATCH_SIZE) {
    const chunk = items.slice(start, start + BATCH_SIZE)
    let raw: RawBatch
    try {
      raw = await apiRequest<RawBatch>(batchPath(entity), { method, body: chunk })
    } catch (err) {
      if (err instanceof ApiError && isRawBatch(err.data)) {
        raw = err.data
      } else if (start === 0) {
        throw err
      } else {
        // Keep the outcome of earlier chunks and report the rest as failed.
        const status = err instanceof ApiError ? err.status : 0
        const error = errorMessage(err, 'Batch request failed.')
        for (let index = start; index < items.length; index += 1) {
          result.items.push({ index, status, error })
          result.failed += 1
        }
        return result
      }
    }
    raw.items.forEach((item, offset) => {
      const index = start + offset
      const source = chunk[offset]
      const id =
        item.id ??
        (typeof source === 'string'
          ? source
          : typeof (source as RecordRow | undefined)?.id === 'string'
            ? String((source as RecordRow).id)
            : typeof item.data?.id === 'string'
              ? item.data.id
              : undefined)
      result.items.push({ ...item, index, id })
    })
    result.ok += raw.ok
    result.failed += raw.failed
    onProgress?.(start + chunk.length)
  }
  return result
}

export function batchFailures(result: BatchResult): BatchItem[] {
  return result.items.filter((item) => item.status < 200 || item.status >= 300)
}

export function parseImport(schema: EntitySchema, text: string): { records: RecordRow[]; dropped: string[] } {
  let parsed: unknown
  try {
    parsed = JSON.parse(text)
  } catch (err) {
    throw new Error(`Invalid JSON: ${errorMessage(err, 'could not parse.')}`)
  }
  const list = Array.isArray(parsed)
    ? parsed
    : parsed && typeof parsed === 'object' && Array.isArray((parsed as { records?: unknown }).records)
      ? (parsed as { records: unknown[] }).records
      : null
  if (!list) throw new Error('Expected a JSON array of records.')
  if (list.length === 0) throw new Error('The import contains no records.')

  const files = new Set((schema.fields ?? []).filter(isFileField).map((field) => field.name))
  const known = new Map((schema.fields ?? []).map((field) => [field.name, field]))
  const dropped = new Set<string>()
  const records = list.map((item, index) => {
    if (!item || typeof item !== 'object' || Array.isArray(item)) {
      throw new Error(`Record ${index + 1} must be an object.`)
    }
    const record: RecordRow = {}
    for (const [key, value] of Object.entries(item as RecordRow)) {
      if (files.has(key)) {
        dropped.add(key)
        continue
      }
      const field = known.get(key)
      if (!field) throw new Error(`Record ${index + 1} has an unknown field "${key}".`)
      if (!isWritableField(field)) {
        dropped.add(key)
        continue
      }
      record[key] = value
    }
    return record
  })
  return { records, dropped: [...dropped] }
}
