export type EntityType = 'base' | 'auth' | 'view'

export type FieldConstraints = {
  default_value?: unknown
  max_value?: unknown
  min_value?: unknown
  validator?: string | null
}

export type ForeignKey = {
  entity: string
  field?: string
  on_delete?: string
  on_update?: string
}

export type SchemaField = {
  id: string
  name: string
  type: string
  required?: boolean
  unique?: boolean
  primary_key?: boolean
  system?: boolean
  hidden?: boolean
  writable?: boolean
  precision?: string | null
  multiple?: boolean
  constraints?: FieldConstraints
  foreign_key?: ForeignKey | null
}

export type RuleMode = '' | 'public' | 'auth' | 'custom'

export type AccessRule = {
  mode: RuleMode | string
  expr?: string
  entity?: string
}

export type EntityRules = {
  list?: AccessRule
  get?: AccessRule
  add?: AccessRule
  update?: AccessRule
  delete?: AccessRule
}

export type AuthFlags = {
  password?: boolean
  otp?: boolean
  oauth?: boolean
  requireEmailVerification?: boolean
}

export type EntitySchema = {
  id: string
  name: string
  type: EntityType
  system?: boolean
  has_api?: boolean
  fields?: SchemaField[]
  rules?: EntityRules
  auth?: AuthFlags
  view_query?: string
}

export type SchemaRecord = {
  id: string
  created: string
  updated: string
  schema: EntitySchema
}

export type ListPage<T> = {
  items: T[]
  items_count: number
  limit: number
  has_more: boolean
  cursor: string
}

export const FIELD_TYPES = [
  'string',
  'int',
  'double',
  'bool',
  'date',
  'json',
  'file',
  'password',
  'secret',
] as const

export const INT_PRECISIONS = ['i8', 'i16', 'i32', 'i64', 'u8', 'u16', 'u32', 'u64'] as const

export const FILTERABLE_TYPES = new Set(['string', 'int', 'double', 'bool', 'date', 'json', 'file'])

export function isWritableField(field: SchemaField): boolean {
  if (field.writable === false) return false
  if (field.primary_key) return false
  if (field.name === 'created' || field.name === 'updated') return false
  if (field.system && !['email', 'password', 'name', 'avatar_url', 'email_verified'].includes(field.name)) {
    return false
  }
  return true
}

export function canFilterField(field: SchemaField): boolean {
  if (field.hidden) return false
  if (!FILTERABLE_TYPES.has(field.type)) return false
  if (field.type === 'file' && field.multiple) return false
  return true
}
