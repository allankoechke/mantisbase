export type EntityType = 'base' | 'auth' | 'view'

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
}

export type EntitySchema = {
  id: string
  name: string
  type: EntityType
  system?: boolean
  has_api?: boolean
  fields?: SchemaField[]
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
