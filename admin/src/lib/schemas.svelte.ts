import { untrack } from 'svelte'
import { apiGet, apiPatch } from './api'
import type { SchemaRecord } from './types'

export type SmtpSettings = {
  host: string
  port: number
  user: string
  password: string
  from: string
  tls: boolean
}

export type Settings = {
  orgName: string
  siteDomain: string
  corsAllowedOrigins: string[]
  maxFileSize: number
  logRetentionDays: number
  databaseDebugLogs: boolean
  adminPalette: string
  adminDarkMode: boolean
  disableAdminRegistration: boolean
  disableSchemaMutations: boolean
  automigrate: boolean
  emailVerificationRequired: boolean
  sessionTimeout: number
  adminSessionTimeout: number
  jwtEnableSetIssuer: boolean
  jwtEnableSetAudience: boolean
  realtimeMaxSseConnections: number
  realtimeMaxWsConnections: number
  realtimeMaxTopicsPerSession: number
  realtimeMaxOutboundMessages: number
  realtimeMaxOutboundBytes: number
  realtimeMaxChannelNameLength: number
  realtimeMaxChannelPayloadBytes: number
  realtimeMaxChannels: number
  realtimeMaxChannelSubscribers: number
  smtp: SmtpSettings
  mantisVersion?: string
}

export const schemaState = $state({
  revision: 0,
  items: [] as SchemaRecord[],
  loaded: false,
})

export const settingsState = $state({
  value: null as Settings | null,
})

let schemasRequest: Promise<SchemaRecord[]> | null = null
let settingsRequest: Promise<Settings> | null = null

export function bumpSchemas(): void {
  schemaState.loaded = false
  schemasRequest = null
  schemaState.revision += 1
}

export function loadSchemas(force = false): Promise<SchemaRecord[]> {
  return untrack(() => {
    if (!force && schemaState.loaded) return Promise.resolve(schemaState.items)
    if (schemasRequest) return schemasRequest
    const revision = schemaState.revision
    const request = apiGet<SchemaRecord[]>('/api/v1/schemas')
      .then((items) => {
        if (revision === schemaState.revision) {
          schemaState.items = items
          schemaState.loaded = true
        }
        return items
      })
      .finally(() => {
        if (schemasRequest === request) schemasRequest = null
      })
    schemasRequest = request
    return request
  })
}

export async function loadSchema(name: string, force = false): Promise<SchemaRecord> {
  if (!force) {
    const cached = (await loadSchemas()).find((item) => item.schema.name === name)
    if (cached) return cached
  }
  const record = await apiGet<SchemaRecord>(`/api/v1/schemas/${encodeURIComponent(name)}`)
  storeSchema(record)
  return record
}

export function storeSchema(record: SchemaRecord, previousName = record.schema.name): void {
  const index = schemaState.items.findIndex((item) => item.id === record.id || item.schema.name === previousName)
  if (index >= 0) schemaState.items[index] = record
  else if (schemaState.loaded) schemaState.items.push(record)
}

export async function patchSchema(name: string, body: Record<string, unknown>): Promise<SchemaRecord> {
  const record = await apiPatch<SchemaRecord>(`/api/v1/schemas/${encodeURIComponent(name)}`, body)
  storeSchema(record, name)
  return record
}

export function loadSettings(force = false): Promise<Settings> {
  return untrack(() => {
    if (!force && settingsState.value) return Promise.resolve(settingsState.value)
    if (settingsRequest) return settingsRequest
    settingsRequest = apiGet<Settings>('/api/v1/sys/settings/config')
      .then((value) => {
        settingsState.value = value
        return value
      })
      .finally(() => {
        settingsRequest = null
      })
    return settingsRequest
  })
}

export async function patchSettings(body: Record<string, unknown>): Promise<Settings> {
  const value = await apiPatch<Settings>('/api/v1/sys/settings/config', body)
  settingsState.value = value
  return value
}

export function clearCaches(): void {
  schemaState.items = []
  schemaState.loaded = false
  schemasRequest = null
  settingsState.value = null
}
