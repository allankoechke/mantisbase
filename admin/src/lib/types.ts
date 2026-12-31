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
  maxSelect?: number
  mimeTypes?: string[]
  maxSize?: number
  protected?: boolean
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

export type IndexDefinition = {
  name: string
  columns: string[]
  unique?: boolean
}

export type EntitySchema = {
  id: string
  name: string
  type: EntityType
  system?: boolean
  has_api?: boolean
  fields?: SchemaField[]
  indexes?: IndexDefinition[]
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

export const FK_POLICIES = ['RESTRICT', 'CASCADE', 'SET NULL', 'SET DEFAULT', 'NO ACTION'] as const

export const VALIDATORS: Record<string, { pattern: RegExp; hint: string }> = {
  '@email': { pattern: /^[a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\.[a-zA-Z]{2,}$/, hint: 'A valid email address.' },
  '@password': { pattern: /^\S{8,}$/, hint: 'At least 8 characters with no whitespace.' },
  '@password-long': {
    pattern: /^(?=.*[a-z])(?=.*[A-Z])(?=.*\d)(?=.*[\W_]).{8,}$/,
    hint: 'At least 8 characters with lowercase, uppercase, a digit, and a symbol.',
  },
}

export function validatorFor(name: string | null | undefined) {
  if (!name) return undefined
  return VALIDATORS[name.startsWith('@') ? name : `@${name}`]
}

export function intRange(precision: string | null | undefined): { min: bigint; max: bigint } {
  const token = precision || 'i32'
  const bits = BigInt(Number(token.slice(1)) || 32)
  if (token.startsWith('u')) return { min: 0n, max: (1n << bits) - 1n }
  return { min: -(1n << (bits - 1n)), max: (1n << (bits - 1n)) - 1n }
}

export function isValidName(name: string): boolean {
  return /^[A-Za-z0-9_]{1,64}$/.test(name)
}

export function systemFieldsFor(type: EntityType): { name: string; type: string }[] {
  if (type === 'view') return []
  const base = [
    { name: 'id', type: 'string' },
    { name: 'created', type: 'date' },
    { name: 'updated', type: 'date' },
  ]
  if (type === 'base') return base
  return [
    ...base,
    { name: 'name', type: 'string' },
    { name: 'email', type: 'string' },
    { name: 'password', type: 'password' },
    { name: 'avatar_url', type: 'string' },
    { name: 'email_verified', type: 'bool' },
  ]
}

export function isTextType(type: string): boolean {
  return type === 'string' || type === 'password' || type === 'secret'
}

export function isNumberType(type: string): boolean {
  return type === 'int' || type === 'double'
}

export function isMultiFile(field: SchemaField): boolean {
  return field.type === 'file' && (Boolean(field.multiple) || (field.maxSelect ?? 1) > 1)
}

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
  if (isMultiFile(field)) return false
  return true
}
