import { formatBytes } from './records'
import { settingsState } from './schemas.svelte'
import { isMultiFile, type AccessRule, type SchemaField } from './types'

const MIME_TYPES: Record<string, string> = {
  jpg: 'image/jpeg',
  jpeg: 'image/jpeg',
  png: 'image/png',
  gif: 'image/gif',
  bmp: 'image/bmp',
  webp: 'image/webp',
  ico: 'image/x-icon',
  tiff: 'image/tiff',
  tif: 'image/tiff',
  svg: 'image/svg+xml',
  pdf: 'application/pdf',
  csv: 'text/csv',
  tsv: 'text/tab-separated-values',
  txt: 'text/plain',
  rtf: 'application/rtf',
  json: 'application/json',
  xml: 'application/xml',
  yaml: 'text/yaml',
  yml: 'text/yaml',
  mp3: 'audio/mpeg',
  wav: 'audio/wav',
  ogg: 'audio/ogg',
  flac: 'audio/flac',
  mp4: 'video/mp4',
  avi: 'video/x-msvideo',
  mov: 'video/quicktime',
  webm: 'video/webm',
  mkv: 'video/x-matroska',
}

export function extensionOf(name: string): string {
  const dot = name.lastIndexOf('.')
  return dot > 0 ? name.slice(dot + 1).toLowerCase() : ''
}

/** Content type the server assigns from the file extension. */
export function contentTypeOf(name: string): string {
  return MIME_TYPES[extensionOf(name)] ?? 'application/octet-stream'
}

export function isImageType(type: string): boolean {
  return type.startsWith('image/') && type !== 'image/svg+xml'
}

export function isInlineSafe(type: string): boolean {
  return isImageType(type) || type.startsWith('video/') || type.startsWith('audio/')
}

export function fileUrl(entity: string, file: string): string {
  return `/api/v1/files/${encodeURIComponent(entity)}/${encodeURIComponent(file)}`
}

export function fileNames(value: unknown): string[] {
  if (Array.isArray(value)) return value.filter((item): item is string => typeof item === 'string' && item.length > 0)
  if (typeof value === 'string' && value) return [value]
  return []
}

export function maxFiles(field: SchemaField): number {
  if (!isMultiFile(field)) return 1
  return field.maxSelect && field.maxSelect > 1 ? field.maxSelect : 99
}

export function globalMaxFileSize(): number {
  return settingsState.value?.maxFileSize ?? 10 * 1024 * 1024
}

export function maxFileSize(field: SchemaField): number {
  return field.maxSize && field.maxSize > 0 ? field.maxSize : globalMaxFileSize()
}

export function acceptList(field: SchemaField): string | undefined {
  const types = field.mimeTypes ?? []
  if (types.length === 0) return undefined
  return types.map((type) => (type.includes('/') || type.startsWith('.') ? type : `.${type}`)).join(',')
}

export function checkUpload(field: SchemaField, file: File): string {
  const limit = maxFileSize(field)
  if (limit > 0 && file.size > limit) return `${file.name} is larger than ${formatBytes(limit)}.`
  const types = field.mimeTypes ?? []
  if (types.length > 0) {
    const ext = extensionOf(file.name)
    const mime = contentTypeOf(file.name)
    const allowed = types.some((type) => {
      const token = type.toLowerCase().replace(/^\./, '')
      return token === mime || token === ext
    })
    if (!allowed) return `${file.name} is not an allowed type for ${field.name}.`
  }
  return ''
}

export function fileHint(field: SchemaField): string {
  const parts = [isMultiFile(field) ? `Up to ${maxFiles(field)} files` : 'One file', `${formatBytes(maxFileSize(field))} each`]
  if (field.mimeTypes?.length) parts.push(field.mimeTypes.join(', '))
  if (field.protected) parts.push('Protected')
  return parts.join(' · ')
}

export type FileDraft = {
  added: File[]
  removed: string[]
  replace: boolean
  clear: boolean
}

export function emptyFileDraft(): FileDraft {
  return { added: [], removed: [], replace: false, clear: false }
}

export function resultingCount(existing: string[], draft: FileDraft): number {
  if (draft.clear) return 0
  if (draft.replace) return draft.added.length
  return existing.filter((name) => !draft.removed.includes(name)).length + draft.added.length
}

export function applyFileDraft(
  field: SchemaField,
  existing: string[],
  draft: FileDraft,
  json: Record<string, unknown>,
  files: Record<string, File[]>,
): void {
  const name = field.name
  const multi = isMultiFile(field)
  if (draft.clear) {
    json[name] = multi ? [] : null
    return
  }
  if (draft.replace || existing.length === 0 || !multi) {
    if (draft.added.length > 0) files[name] = draft.added
    return
  }
  if (draft.added.length > 0) files[`${name}+`] = draft.added
  if (draft.removed.length > 0) json[`${name}-`] = draft.removed
}

export const FILE_RULES = ['get', 'update', 'delete'] as const
export type FileRuleName = (typeof FILE_RULES)[number]
export type FileRules = Record<FileRuleName, AccessRule>
