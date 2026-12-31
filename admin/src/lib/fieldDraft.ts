import { localKey } from './localKey'
import { intRange, isNumberType, isTextType, isValidName, type SchemaField, type SchemaRecord } from './types'

type NumberInput = number | string | null

export type FieldDraft = {
  key: string
  name: string
  type: string
  required: boolean
  unique: boolean
  hidden: boolean
  writable: boolean
  multiple: boolean
  maxSelect: NumberInput
  mimeTypes: string
  maxSize: NumberInput
  protected: boolean
  precision: string
  validator: string
  defaultValue: string
  minValue: NumberInput
  maxValue: NumberInput
  fkEntity: string
  fkField: string
  fkOnDelete: string
  fkOnUpdate: string
}

/** Placeholder for a foreign key to the entity currently being created. */
export const SELF_REF = '@self'

export function emptyFieldDraft(partial: Partial<FieldDraft> = {}): FieldDraft {
  return {
    key: localKey(),
    name: '',
    type: 'string',
    required: false,
    unique: false,
    hidden: false,
    writable: true,
    multiple: false,
    maxSelect: 99,
    mimeTypes: '',
    maxSize: 0,
    protected: false,
    precision: 'i32',
    validator: '',
    defaultValue: '',
    minValue: null,
    maxValue: null,
    fkEntity: '',
    fkField: 'id',
    fkOnDelete: 'RESTRICT',
    fkOnUpdate: 'RESTRICT',
    ...partial,
  }
}

function numberOrNull(value: unknown): number | null {
  return typeof value === 'number' && Number.isFinite(value) ? value : null
}

function defaultToText(type: string, value: unknown): string {
  if (value === null || value === undefined) return ''
  if (type === 'json' || typeof value === 'object') return JSON.stringify(value)
  return String(value)
}

export function draftFromField(field: SchemaField): FieldDraft {
  const multiple = Boolean(field.multiple) || (field.maxSelect ?? 1) > 1
  return emptyFieldDraft({
    name: field.name,
    type: field.type,
    required: Boolean(field.required),
    unique: Boolean(field.unique),
    hidden: Boolean(field.hidden),
    writable: field.writable !== false,
    multiple,
    maxSelect: multiple ? (field.maxSelect ?? 99) : 99,
    mimeTypes: (field.mimeTypes ?? []).join(', '),
    maxSize: field.maxSize ?? 0,
    protected: Boolean(field.protected),
    precision: field.precision || 'i32',
    validator: field.constraints?.validator ?? '',
    defaultValue: defaultToText(field.type, field.constraints?.default_value),
    minValue: numberOrNull(field.constraints?.min_value),
    maxValue: numberOrNull(field.constraints?.max_value),
    fkEntity: field.foreign_key?.entity ?? '',
    fkField: field.foreign_key?.field || 'id',
    fkOnDelete: field.foreign_key?.on_delete || 'RESTRICT',
    fkOnUpdate: field.foreign_key?.on_update || 'RESTRICT',
  })
}

export function isPasswordField(draft: FieldDraft): boolean {
  return draft.type === 'password' || draft.name.trim() === 'password'
}

export function supportsBounds(type: string): boolean {
  return isTextType(type) || isNumberType(type)
}

export function supportsValidator(type: string): boolean {
  return type === 'string' || type === 'password'
}

export function supportsDefault(type: string): boolean {
  return !['file', 'password', 'secret'].includes(type)
}

/** Reset options that no longer fit after the field type changes. */
export function changeFieldType(draft: FieldDraft, type: string): void {
  const previous = draft.type
  draft.type = type
  if (previous === type) return
  draft.defaultValue = ''
  draft.minValue = null
  draft.maxValue = null
  draft.validator = ''
  draft.fkEntity = ''
  draft.fkField = 'id'
  if (type === 'password') {
    draft.validator = '@password'
    draft.minValue = 8
  }
}

function parseNumber(value: NumberInput, label: string, name: string): number | null {
  if (value === null || value === '') return null
  const parsed = Number(value)
  if (!Number.isFinite(parsed)) throw new Error(`${label} for ${name} must be a number.`)
  return parsed
}

function parseDefault(draft: FieldDraft, name: string): unknown {
  const raw = draft.defaultValue
  if (!supportsDefault(draft.type) || raw === '') return null
  switch (draft.type) {
    case 'int': {
      const value = Number(raw)
      if (!Number.isInteger(value)) throw new Error(`Default for ${name} must be an integer.`)
      return value
    }
    case 'double': {
      const value = Number(raw)
      if (!Number.isFinite(value)) throw new Error(`Default for ${name} must be a number.`)
      return value
    }
    case 'bool':
      return raw === 'true'
    case 'json':
      try {
        return JSON.parse(raw)
      } catch {
        throw new Error(`Default for ${name} must be valid JSON.`)
      }
    default:
      return raw
  }
}

export function constraintsPayload(draft: FieldDraft): Record<string, unknown> {
  const name = draft.name.trim()
  const bounded = supportsBounds(draft.type)
  const min = bounded ? parseNumber(draft.minValue, 'Minimum', name) : null
  const max = bounded ? parseNumber(draft.maxValue, 'Maximum', name) : null
  if (min !== null && max !== null && min > max) throw new Error(`Minimum for ${name} is greater than its maximum.`)
  for (const bound of [min, max]) {
    if (bound === null) continue
    if (isTextType(draft.type) && (!Number.isInteger(bound) || bound < 0)) {
      throw new Error(`Length limits for ${name} must be whole numbers of 0 or more.`)
    }
    if (draft.type === 'int') {
      const range = intRange(draft.precision)
      if (!Number.isInteger(bound) || BigInt(bound) < range.min || BigInt(bound) > range.max) {
        throw new Error(`Limits for ${name} must be integers between ${range.min} and ${range.max}.`)
      }
    }
  }
  return {
    validator: supportsValidator(draft.type) && draft.validator ? draft.validator : null,
    default_value: parseDefault(draft, name),
    min_value: min,
    max_value: max,
  }
}

export function fieldPayload(draft: FieldDraft, original?: SchemaField, selfEntity = ''): Record<string, unknown> {
  const id = original?.id
  const name = draft.name.trim()
  if (!isValidName(name)) {
    throw new Error(`Field name "${name}" must be 1–64 letters, numbers, or underscores.`)
  }
  const field: Record<string, unknown> = {
    name,
    type: draft.type,
    required: draft.required,
    unique: draft.unique,
    hidden: isPasswordField(draft) || draft.hidden,
    writable: draft.writable,
  }
  if (id) field.id = id
  if (draft.type === 'int') field.precision = draft.precision
  if (draft.type === 'file') {
    const maxSelect = draft.multiple ? parseNumber(draft.maxSelect, 'Max files', name) ?? 99 : 1
    if (draft.multiple && (!Number.isInteger(maxSelect) || maxSelect < 2)) {
      throw new Error(`Max files for ${name} must be a whole number of 2 or more.`)
    }
    const maxSize = parseNumber(draft.maxSize, 'Max size', name) ?? 0
    if (!Number.isInteger(maxSize) || maxSize < 0 || maxSize > 2_147_483_647) {
      throw new Error(`Max size for ${name} must be a whole number of bytes.`)
    }
    field.multiple = draft.multiple
    field.maxSelect = maxSelect
    field.maxSize = maxSize
    field.protected = draft.protected
    field.mimeTypes = draft.mimeTypes
      .split(/[,\n]/)
      .map((item) => item.trim())
      .filter(Boolean)
  }
  const constraints = constraintsPayload(draft)
  if (id) {
    if (original?.type === draft.type) {
      // Leave stored values alone where this editor offers no control for them.
      if (!supportsDefault(draft.type)) delete constraints.default_value
      if (!supportsValidator(draft.type)) delete constraints.validator
      if (!supportsBounds(draft.type)) {
        delete constraints.min_value
        delete constraints.max_value
      }
    }
    field.constraints = constraints
  } else {
    const set = Object.fromEntries(Object.entries(constraints).filter(([, value]) => value !== null))
    if (draft.type === 'password') field.constraints = constraints
    else if (Object.keys(set).length > 0) field.constraints = set
  }
  if (draft.fkEntity) {
    field.foreign_key = {
      entity: draft.fkEntity === SELF_REF ? selfEntity : draft.fkEntity,
      field: draft.fkField || 'id',
      on_delete: draft.fkOnDelete,
      on_update: draft.fkOnUpdate,
    }
  } else if (original?.foreign_key) {
    field.foreign_key = null
  }
  return field
}

export function hasCustomOptions(draft: FieldDraft): boolean {
  const set = (value: NumberInput) => value !== null && value !== ''
  return (
    draft.required ||
    draft.unique ||
    draft.hidden ||
    !draft.writable ||
    Boolean(draft.validator) ||
    Boolean(draft.defaultValue) ||
    set(draft.minValue) ||
    set(draft.maxValue) ||
    Boolean(draft.fkEntity) ||
    (draft.type === 'int' && draft.precision !== 'i32') ||
    (draft.type === 'file' &&
      (draft.multiple || draft.protected || Boolean(draft.mimeTypes.trim()) || Number(draft.maxSize ?? 0) > 0))
  )
}

export function schemaNames(schemas: SchemaRecord[]): string[] {
  return schemas.map((item) => item.schema.name)
}
