import { localKey } from './localKey'
import { isValidName, type IndexDefinition } from './types'

export type IndexDraft = { key: string; name: string; columns: string[]; unique: boolean }

export function indexDraft(index?: IndexDefinition): IndexDraft {
  return {
    key: localKey(),
    name: index?.name ?? '',
    columns: [...(index?.columns ?? [])],
    unique: Boolean(index?.unique),
  }
}

export function indexesPayload(drafts: IndexDraft[], columns: string[]): IndexDefinition[] {
  const seen = new Set<string>()
  return drafts.map((draft) => {
    const name = draft.name.trim()
    if (!isValidName(name)) throw new Error(`Index name "${name}" must be 1–64 letters, numbers, or underscores.`)
    if (seen.has(name.toLowerCase())) throw new Error(`Index ${name} is listed more than once.`)
    seen.add(name.toLowerCase())
    if (draft.columns.length === 0) throw new Error(`Add at least one column to index ${name}.`)
    const missing = draft.columns.find((column) => !columns.includes(column))
    if (missing) throw new Error(`Index ${name} uses missing field ${missing}.`)
    return { name, columns: [...draft.columns], unique: draft.unique }
  })
}

export function renameIndexColumn<T extends { columns: string[] }>(indexes: T[], from: string, to: string): T[] {
  return indexes.map((index) => ({
    ...index,
    columns: index.columns.map((column) => (column === from ? to : column)),
  }))
}

export function dropIndexColumn<T extends { columns: string[] }>(indexes: T[], column: string): T[] {
  return indexes
    .map((index) => ({ ...index, columns: index.columns.filter((item) => item !== column) }))
    .filter((index) => index.columns.length > 0)
}
