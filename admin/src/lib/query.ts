import { localKey } from './localKey'
import { fromDateInput, type RecordRow } from './records'
import { isMultiFile, type SchemaField } from './types'

export type FilterOp = 'eq' | 'ne' | 'gt' | 'gte' | 'lt' | 'lte' | 'in' | 'like' | 'null'
export type FilterCondition = { key: string; field: string; op: FilterOp; value: string }
export type FilterObject = Record<string, Partial<Record<FilterOp, unknown>>>
export type SortKey = { field: string; desc: boolean }

export const MAX_SORT_KEYS = 5
export const MAX_IN_VALUES = 100
export const MAX_LIKE_LENGTH = 128
export const MAX_LIKE_WILDCARDS = 8

export const OP_LABELS: Record<FilterOp, string> = {
  eq: 'equals',
  ne: 'does not equal',
  gt: 'greater than',
  gte: 'at least',
  lt: 'less than',
  lte: 'at most',
  in: 'is one of',
  like: 'matches',
  null: 'is empty',
}

function sensitive(field: SchemaField): boolean {
  return field.type === 'password' || field.type === 'secret' || field.name === 'password'
}

export function operatorsFor(field: SchemaField): FilterOp[] {
  if (sensitive(field)) return []
  if (isMultiFile(field)) return ['null']
  const ops: FilterOp[] = ['eq', 'ne']
  if (['string', 'int', 'double', 'date', 'file'].includes(field.type)) ops.push('gt', 'gte', 'lt', 'lte')
  if (field.type !== 'json') ops.push('in')
  if (field.type === 'string' || field.type === 'file') ops.push('like')
  ops.push('null')
  return ops
}

export function canSort(field: SchemaField): boolean {
  return !sensitive(field) && !isMultiFile(field) && field.type !== 'json'
}

export function newCondition(field: SchemaField): FilterCondition {
  const op = operatorsFor(field)[0] ?? 'eq'
  return { key: localKey(), field: field.name, op, value: defaultValue(field, op) }
}

export function defaultValue(field: SchemaField, op: FilterOp): string {
  if (op === 'null') return 'true'
  if (field.type === 'bool' && op !== 'in') return 'true'
  return ''
}

function scalar(field: SchemaField, raw: string): unknown {
  const text = raw.trim()
  if (text === '') throw new Error(`Enter a filter value for ${field.name}.`)
  switch (field.type) {
    case 'bool':
      if (text !== 'true' && text !== 'false') throw new Error(`${field.name} must be true or false.`)
      return text === 'true'
    case 'int': {
      const value = Number(text)
      if (!Number.isInteger(value)) throw new Error(`${field.name} must be a whole number.`)
      return value
    }
    case 'double': {
      const value = Number(text)
      if (!Number.isFinite(value)) throw new Error(`${field.name} must be a number.`)
      return value
    }
    case 'json': {
      let value: unknown
      try {
        value = JSON.parse(text)
      } catch {
        throw new Error(`${field.name} must be valid JSON.`)
      }
      if (value === null) throw new Error(`Use "is empty" to match empty ${field.name} values.`)
      return value
    }
    case 'date':
      return fromDateInput(text)
    default:
      return raw
  }
}

export function buildFilter(conditions: FilterCondition[], fields: SchemaField[]): FilterObject | null {
  const filter: FilterObject = {}
  for (const condition of conditions) {
    const field = fields.find((item) => item.name === condition.field)
    if (!field) continue
    const ops = (filter[field.name] ??= {})
    if (condition.op in ops) throw new Error(`${field.name} already has a "${OP_LABELS[condition.op]}" condition.`)
    if (condition.op === 'null') {
      ops.null = condition.value !== 'false'
    } else if (condition.op === 'in') {
      const parts = condition.value
        .split(',')
        .map((item) => item.trim())
        .filter(Boolean)
      if (parts.length === 0) throw new Error(`Enter at least one value for ${field.name}.`)
      if (parts.length > MAX_IN_VALUES) throw new Error(`${field.name} accepts at most ${MAX_IN_VALUES} values.`)
      ops.in = parts.map((part) => scalar(field, part))
    } else if (condition.op === 'like') {
      const pattern = condition.value
      if (!pattern) throw new Error(`Enter a pattern for ${field.name}.`)
      if (new TextEncoder().encode(pattern).length > MAX_LIKE_LENGTH) {
        throw new Error(`Patterns for ${field.name} are limited to ${MAX_LIKE_LENGTH} characters.`)
      }
      if ((pattern.match(/[%_]/g) ?? []).length > MAX_LIKE_WILDCARDS) {
        throw new Error(`Patterns for ${field.name} allow at most ${MAX_LIKE_WILDCARDS} wildcards.`)
      }
      ops.like = pattern
    } else {
      ops[condition.op] = scalar(field, condition.value)
    }
  }
  return Object.keys(filter).length > 0 ? filter : null
}

export function describeFilter(filter: FilterObject): string {
  return Object.entries(filter)
    .flatMap(([field, ops]) =>
      Object.entries(ops).map(([op, value]) => {
        if (op === 'null') return `${field} ${value ? 'is empty' : 'is not empty'}`
        return `${field} ${OP_LABELS[op as FilterOp]} ${Array.isArray(value) ? value.join(', ') : String(typeof value === 'object' ? JSON.stringify(value) : value)}`
      }),
    )
    .join(' and ')
}

export function sortParam(keys: SortKey[]): string {
  return keys.map((key) => `${key.field}:${key.desc ? 'desc' : 'asc'}`).join(',')
}

export function inferType(value: unknown): string | null {
  if (value === null || value === undefined) return null
  if (typeof value === 'boolean') return 'bool'
  if (typeof value === 'number') return Number.isInteger(value) ? 'int' : 'double'
  if (typeof value === 'object') return 'json'
  if (typeof value === 'string' && /^\d{4}-\d{2}-\d{2}[ T]\d{2}:\d{2}:\d{2}/.test(value)) return 'date'
  return 'string'
}

/** Merge columns seen in view rows, keeping columns that a projection left out. */
export function mergeInferred(previous: SchemaField[], rows: RecordRow[]): SchemaField[] {
  const byName = new Map(previous.map((field) => [field.name, field]))
  for (const row of rows) {
    for (const [name, value] of Object.entries(row)) {
      const type = inferType(value)
      const known = byName.get(name)
      if (!known) byName.set(name, { id: type ? name : `?${name}`, name, type: type ?? 'string' })
      else if (type && (known.id.startsWith('?') || (known.type === 'int' && type === 'double'))) {
        byName.set(name, { ...known, id: name, type })
      }
    }
  }
  return [...byName.values()]
}
