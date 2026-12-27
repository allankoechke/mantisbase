import type { SchemaField, SchemaRecord } from './types'

export type FieldDraft = {
  key: string
  name: string
  type: string
  required: boolean
  unique: boolean
  hidden: boolean
  writable: boolean
  multiple: boolean
  precision: string
  validator: string
  fkEntity: string
  fkField: string
  fkOnDelete: string
}

export function emptyFieldDraft(partial: Partial<FieldDraft> = {}): FieldDraft {
  return {
    key: partial.key ?? crypto.randomUUID(),
    name: partial.name ?? '',
    type: partial.type ?? 'string',
    required: partial.required ?? false,
    unique: partial.unique ?? false,
    hidden: partial.hidden ?? false,
    writable: partial.writable ?? true,
    multiple: partial.multiple ?? false,
    precision: partial.precision ?? 'i32',
    validator: partial.validator ?? '',
    fkEntity: partial.fkEntity ?? '',
    fkField: partial.fkField ?? 'id',
    fkOnDelete: partial.fkOnDelete ?? 'RESTRICT',
  }
}

export function draftFromField(field: SchemaField): FieldDraft {
  return emptyFieldDraft({
    name: field.name,
    type: field.type,
    required: Boolean(field.required),
    unique: Boolean(field.unique),
    hidden: Boolean(field.hidden),
    writable: field.writable !== false,
    multiple: Boolean(field.multiple),
    precision: field.precision || 'i32',
    validator: field.constraints?.validator ?? '',
    fkEntity: field.foreign_key?.entity ?? '',
    fkField: field.foreign_key?.field || 'id',
    fkOnDelete: field.foreign_key?.on_delete || 'RESTRICT',
  })
}

export function fieldPayload(draft: FieldDraft, id?: string): Record<string, unknown> {
  const field: Record<string, unknown> = {
    name: draft.name.trim(),
    type: draft.type,
    required: draft.required,
    unique: draft.unique,
    hidden: draft.hidden,
    writable: draft.writable,
  }
  if (id) field.id = id
  if (draft.type === 'int') field.precision = draft.precision
  if (draft.type === 'file') field.multiple = draft.multiple
  if (draft.validator) field.constraints = { validator: draft.validator }
  if (draft.fkEntity) {
    field.foreign_key = {
      entity: draft.fkEntity,
      field: draft.fkField || 'id',
      on_delete: draft.fkOnDelete,
    }
  }
  return field
}

export function hasCustomOptions(draft: FieldDraft): boolean {
  return (
    draft.required ||
    draft.unique ||
    draft.hidden ||
    !draft.writable ||
    Boolean(draft.validator) ||
    Boolean(draft.fkEntity) ||
    (draft.type === 'int' && draft.precision !== 'i32') ||
    (draft.type === 'file' && draft.multiple)
  )
}

export function schemaNames(schemas: SchemaRecord[]): string[] {
  return schemas.map((item) => item.schema.name)
}
