import { apiRequest } from './api'
import { tokenizeMbs, type MbsToken, type MbsTokenKind } from './mbs-highlight'

export type ExprField = { name: string; type: string }

export type ExprFix = { title: string; start: number; end: number; replacement: string }

export type ExprDiagnostic = {
  severity: 'error' | 'warning' | 'hint'
  code: string
  message: string
  start: number
  end: number
  line: number
  column: number
  fix: ExprFix | null
}

export type ExprCatalogEntry = {
  name: string
  method: boolean
  signature: string
  receiver: string
  returns: string
  doc: string
}

export type ExprSchema = string | { type?: string; fields?: Record<string, ExprSchema>; open?: boolean }

export type ExprCheck = {
  valid: boolean
  diagnostics: ExprDiagnostic[]
  catalog: ExprCatalogEntry[]
  schema: Record<string, ExprSchema>
}

export type ExprContext = { record: boolean; fields: ExprField[]; userFields: ExprField[] }

export function checkExpr(expr: string, context: ExprContext, signal?: AbortSignal): Promise<ExprCheck> {
  return apiRequest<ExprCheck>('/api/v1/rules/check', { method: 'POST', body: { expr, ...context }, signal })
}

/** Fields worth suggesting in a rule expression. */
export function exprFields(fields: readonly { name: string; type: string; hidden?: boolean }[]): ExprField[] {
  const seen = new Map<string, ExprField>()
  for (const field of fields) {
    if (!field.name || field.type === 'password' || field.type === 'secret' || field.hidden) continue
    if (!seen.has(field.name)) seen.set(field.name, { name: field.name, type: field.type })
  }
  return [...seen.values()]
}

export type ExprSegment = { text: string; kind: MbsTokenKind | ''; severity: ExprDiagnostic['severity'] | '' }

const RANK = { error: 3, warning: 2, hint: 1 }

/** Splits source into highlighted runs marked with the worst diagnostic covering them. */
export function highlightExpr(src: string, diagnostics: readonly ExprDiagnostic[]): ExprSegment[] {
  const ranges = diagnostics.map((d) => {
    let start = Math.min(d.start, src.length)
    let end = Math.min(Math.max(d.end, start), src.length)
    if (start === end) {
      if (end < src.length) end++
      else if (start > 0) start--
    }
    return { start, end, severity: d.severity }
  })
  const cuts = new Set<number>([0, src.length])
  const tokens = tokenizeMbs(src)
  for (const t of tokens) {
    cuts.add(t.start)
    cuts.add(t.end)
  }
  for (const r of ranges) {
    cuts.add(r.start)
    cuts.add(r.end)
  }
  const points = [...cuts].sort((a, b) => a - b)
  const out: ExprSegment[] = []
  let ti = 0
  for (let i = 0; i + 1 < points.length; i++) {
    const a = points[i]
    const b = points[i + 1]
    while (ti < tokens.length && tokens[ti].end <= a) ti++
    const token = tokens[ti]
    const kind = token && token.start <= a ? token.kind : ''
    let severity: ExprSegment['severity'] = ''
    for (const r of ranges) {
      if (r.start <= a && r.end >= b && (!severity || RANK[r.severity] > RANK[severity])) severity = r.severity
    }
    out.push({ text: src.slice(a, b), kind, severity })
  }
  return out
}

export type Completion = {
  label: string
  insert: string
  /** Caret offset from the end of the inserted text. */
  caret: number
  kind: 'variable' | 'field' | 'method' | 'function' | 'keyword'
  detail: string
  doc: string
}

export type CompletionResult = { start: number; end: number; items: Completion[] }

function typeOf(schema: ExprSchema | undefined): string {
  if (!schema) return 'any'
  if (typeof schema === 'string') return schema
  return schema.type ?? (schema.fields ? 'object' : 'any')
}

function fieldsOf(schema: ExprSchema | undefined): Record<string, ExprSchema> {
  return schema && typeof schema === 'object' ? (schema.fields ?? {}) : {}
}

function call(entry: ExprCatalogEntry): Completion {
  const params = entry.signature.slice(entry.name.length + 1, -1)
  const kind = entry.method ? 'method' : 'function'
  if (params.startsWith('item =>') && !params.endsWith('?')) {
    return { label: entry.name, insert: `${entry.name}(item => )`, caret: -1, kind, detail: entry.signature, doc: entry.doc }
  }
  const inside = params !== '' && !params.split(',').every((p) => p.trim().endsWith('?'))
  return {
    label: entry.name,
    insert: `${entry.name}()`,
    caret: inside ? -1 : 0,
    kind,
    detail: entry.signature,
    doc: entry.doc,
  }
}

function receiverAt(src: string, tokens: MbsToken[], index: number, schema: Record<string, ExprSchema>, catalog: ExprCatalogEntry[]): ExprSchema | undefined {
  const text = (i: number) => src.slice(tokens[i].start, tokens[i].end)
  const path: string[] = []
  let i = index
  while (i >= 0) {
    const t = tokens[i]
    const word = text(i)
    if (t.kind === 'variable') {
      let current: ExprSchema | undefined = schema[word.slice(1)]
      for (const name of path.reverse()) current = fieldsOf(current)[name]
      return current
    }
    if (t.kind === 'field' && i > 0 && text(i - 1) === '.') {
      path.push(word)
      i -= 2
      continue
    }
    if (path.length) return undefined
    if (t.kind === 'string') return 'string'
    if (t.kind === 'number') return 'number'
    if (word === ']' || word === ')') {
      const open = word === ']' ? '[' : '('
      let depth = 0
      for (let k = i; k >= 0; k--) {
        const s = text(k)
        if (s === word) depth++
        else if (s === open && --depth === 0) {
          const before = tokens[k - 1]
          if (word === ']') return before && ['variable', 'field', 'identifier'].includes(before.kind) ? undefined : 'array'
          if (before && (before.kind === 'method' || before.kind === 'function')) {
            const entry = catalog.find((e) => e.name === text(k - 1) && e.method === (before.kind === 'method'))
            return entry?.returns
          }
          return undefined
        }
      }
    }
    return undefined
  }
  return undefined
}

export function completeExpr(
  src: string,
  caret: number,
  schema: Record<string, ExprSchema>,
  catalog: ExprCatalogEntry[],
  force = false,
): CompletionResult | null {
  const all = tokenizeMbs(src)
  for (const t of all) {
    if ((t.kind === 'string' || t.kind === 'comment') && t.start < caret && caret <= t.end) {
      const body = src.slice(t.start, t.end)
      const closed =
        t.kind === 'string'
          ? body.length > 1 && body[body.length - 1] === body[0] && (body[0] === '"' || body[0] === "'" || body[0] === '`')
          : body.startsWith('/*') && body.endsWith('*/') && body.length >= 4
      if (caret < t.end || !closed) return null
    }
  }
  const tokens = all.filter((t) => t.kind !== 'comment')
  const text = (t: MbsToken) => src.slice(t.start, t.end)

  let index = tokens.findIndex((t) => t.start < caret && caret <= t.end)
  let start = caret
  let end = caret
  let prefix = ''
  let variable = false
  const current = index >= 0 ? tokens[index] : undefined
  if (current) {
    const word = text(current)
    if (current.kind === 'variable' || word === '@') {
      variable = true
      start = current.start
      end = current.end
      prefix = src.slice(start + 1, caret)
      index--
    } else if (/^[A-Za-z_][A-Za-z0-9_]*$/.test(word)) {
      start = current.start
      end = current.end
      prefix = src.slice(start, caret)
      index--
    } else if (current.kind === 'number') {
      return null
    }
  } else {
    index = tokens.findLastIndex((t) => t.end <= caret)
  }

  const before = index >= 0 ? tokens[index] : undefined
  const items: Completion[] = []
  const variables = () =>
    Object.entries(schema).map<Completion>(([name, s]) => ({
      label: `@${name}`,
      insert: `@${name}`,
      caret: 0,
      kind: 'variable',
      detail: typeOf(s),
      doc: Object.keys(fieldsOf(s)).slice(0, 8).join(', '),
    }))

  if (variable) {
    items.push(...variables())
  } else if (before && text(before) === '.') {
    const receiver = receiverAt(src, tokens, index - 1, schema, catalog)
    const type = typeOf(receiver)
    for (const [name, s] of Object.entries(fieldsOf(receiver))) {
      if (!/^[A-Za-z_][A-Za-z0-9_]*$/.test(name)) continue
      items.push({ label: name, insert: name, caret: 0, kind: 'field', detail: typeOf(s), doc: '' })
    }
    for (const entry of catalog) {
      if (!entry.method) continue
      if (type !== 'any' && entry.receiver !== 'any' && !entry.receiver.split('|').includes(type)) continue
      items.push(call(entry))
    }
  } else if (prefix || force) {
    if (before && text(before) === 'let') return null
    items.push(...variables())
    for (const entry of catalog) if (!entry.method) items.push(call(entry))
    for (const word of ['true', 'false', 'null', 'let', 'in']) {
      items.push({ label: word, insert: word, caret: 0, kind: 'keyword', detail: 'keyword', doc: '' })
    }
  } else {
    return null
  }

  const needle = prefix.toLowerCase()
  const key = (c: Completion) => c.label.replace(/^@/, '').toLowerCase()
  const matches = items
    .filter((c) => key(c).includes(needle))
    .sort((a, b) => Number(key(b).startsWith(needle)) - Number(key(a).startsWith(needle)))
  if (!matches.length) return null
  if (matches.length === 1 && src.slice(start, end) === matches[0].insert) return null
  return { start, end, items: matches }
}
