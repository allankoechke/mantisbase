import { canSort, operatorsFor } from './query'
import { isMultiFile, isNumberType, isTextType, isWritableField, validatorFor, type EntitySchema, type EntityRules, type SchemaField } from './types'

const EMAIL = 'user@example.com'
const PASSWORD = 'Example-pass1'
const ID = 'RECORD_ID'
const FILE = 'abC82xM01qP_image.png'
const STAMP = '2026-01-01 12:00:00'
const TOKEN = 'eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9...'

export type DocLang = 'js' | 'python' | 'go' | 'curl'

export const DOC_LANGS: { id: DocLang; label: string; link?: string; install?: string }[] = [
  { id: 'js', label: 'JS SDK', link: 'https://github.com/koaleygroup/mantisbase-sdk-js', install: 'npm install mantisbase-sdk' },
  { id: 'python', label: 'Python SDK', link: 'https://github.com/koaleygroup/mantisbase-sdk-python', install: 'pip install mantisbase-sdk' },
  { id: 'go', label: 'Go SDK', link: 'https://github.com/koaleygroup/mantisbase-sdk-go', install: 'go get github.com/koaleygroup/mantisbase-sdk-go' },
  { id: 'curl', label: 'curl' },
]

export type DocParam = { name: string; type: string; required?: boolean; description: string; example?: string }
export type DocTable = { title: string; params: DocParam[] }
export type DocResponse = { status: string; body?: unknown; text?: string }
export type DocEndpoint = {
  method: 'GET' | 'POST' | 'PATCH' | 'DELETE' | 'WS'
  path: string
  access: string
  note?: string
  tables: DocTable[]
  responses: DocResponse[]
}
export type DocSection = {
  id: string
  title: string
  group: 'records' | 'auth'
  description: string
  examples: Record<DocLang, string>
  endpoints: DocEndpoint[]
}

type Obj = Record<string, unknown>

function sampleValue(field: SchemaField): unknown {
  const fallback = field.constraints?.default_value
  if (fallback !== undefined && fallback !== null && fallback !== '') return fallback
  if (field.foreign_key) return `${field.foreign_key.entity.toUpperCase()}_${(field.foreign_key.field || 'id').toUpperCase()}`
  const validator = field.constraints?.validator?.replace(/^@/, '')
  if (validator === 'email' || field.name === 'email') return EMAIL
  if (field.name === 'avatar_url') return 'https://example.com/avatar.png'
  if (validator?.startsWith('password')) return PASSWORD
  switch (field.type) {
    case 'bool':
      return true
    case 'int':
    case 'double': {
      const min = Number(field.constraints?.min_value)
      const max = Number(field.constraints?.max_value)
      let value = field.type === 'int' ? 1 : 1.5
      if (field.constraints?.min_value != null && Number.isFinite(min)) value = Math.max(value, min)
      if (field.constraints?.max_value != null && Number.isFinite(max)) value = Math.min(value, max)
      return value
    }
    case 'date':
      return '2026-01-01T12:00:00'
    case 'json':
      return { key: 'value' }
    case 'password':
      return PASSWORD
    case 'secret':
      return 'secret-value'
    case 'file':
      return FILE
    default: {
      const min = Number(field.constraints?.min_value)
      const max = Number(field.constraints?.max_value)
      let value = 'value'
      if (field.constraints?.min_value != null && Number.isFinite(min) && min > value.length) value = value.padEnd(Math.min(min, 64), 'x')
      if (field.constraints?.max_value != null && Number.isFinite(max) && max > 0) value = value.slice(0, max)
      return value
    }
  }
}

function storedValue(field: SchemaField): unknown {
  if (field.name === 'id' || field.primary_key) return ID
  if (field.type === 'date') return STAMP
  if (field.type === 'secret') return '********'
  if (field.type === 'file') return isMultiFile(field) ? [FILE] : FILE
  return sampleValue(field)
}

function filterExample(field: SchemaField): Obj {
  const ops = operatorsFor(field)
  const value = sampleValue(field)
  if (ops.includes('like') && !field.foreign_key && field.type === 'string') return { [field.name]: { like: '%value%' } }
  if ((isNumberType(field.type) || field.type === 'date') && !field.foreign_key) return { [field.name]: { gte: value } }
  if (ops.includes('eq')) return { [field.name]: { eq: value } }
  return { [field.name]: { null: false } }
}

function multipartValue(value: unknown): string {
  return typeof value === 'object' ? JSON.stringify(value) : String(value)
}

const q = (value: string) => JSON.stringify(value)

function literal(lang: Exclude<DocLang, 'curl'>, value: unknown, indent = 0): string {
  const pad = ' '.repeat(indent + 2)
  const end = ' '.repeat(indent)
  if (value === null || value === undefined) return lang === 'python' ? 'None' : lang === 'go' ? 'nil' : 'null'
  if (typeof value === 'boolean') return lang === 'python' ? (value ? 'True' : 'False') : String(value)
  if (typeof value !== 'object') return JSON.stringify(value)
  if (Array.isArray(value)) {
    const items = value.map((item) => literal(lang, item, indent + 2))
    const [open, close] = lang === 'go' ? ['[]any{', '}'] : ['[', ']']
    if (!items.length) return open + close
    if (value.every((item) => typeof item !== 'object' || item === null)) return `${open}${items.join(', ')}${close}`
    return `${open}\n${items.map((item) => pad + item + ',').join('\n')}\n${end}${close}`
  }
  const entries = Object.entries(value as Obj)
  const open = lang === 'go' ? 'map[string]any{' : '{'
  if (!entries.length) return `${open}}`
  const key = (name: string) => (lang === 'js' && /^[A-Za-z_$][\w$]*$/.test(name) ? name : q(name))
  const lines = entries.map(([name, item]) => `${pad}${key(name)}: ${literal(lang, item, indent + 2)},`)
  return `${open}\n${lines.join('\n')}\n${end}}`
}

function shellQuote(value: string): string {
  return `'${value.replace(/'/g, `'\\''`)}'`
}

type CurlOpts = { auth?: boolean; body?: unknown; form?: [string, string][]; query?: [string, string][]; stream?: boolean }

function curl(origin: string, method: string, path: string, opts: CurlOpts = {}): string {
  const flags = [opts.stream ? '-N' : '', opts.query?.length ? '-G' : '', method === 'GET' ? '' : `-X ${method}`].filter(Boolean)
  const parts = [`curl ${[...flags, `"${origin}${path}"`].join(' ')}`]
  if (opts.auth) parts.push('-H "Authorization: Bearer TOKEN"')
  for (const [name, value] of opts.query ?? []) parts.push(`--data-urlencode ${shellQuote(`${name}=${value}`)}`)
  for (const [name, value] of opts.form ?? []) parts.push(`-F ${shellQuote(`${name}=${value}`)}`)
  if (opts.body !== undefined) {
    parts.push('-H "Content-Type: application/json"')
    parts.push(`-d ${shellQuote(JSON.stringify(opts.body, null, 2))}`)
  }
  return parts.join(' \\\n  ')
}

type Call = {
  comment: string
  result?: string
  js: string
  py: string
  go: string
  goVoid?: boolean
  http: string
}

function fieldType(field: SchemaField): string {
  if (field.type === 'file') return isMultiFile(field) ? 'File[]' : 'File'
  if (isNumberType(field.type)) return 'Number'
  if (field.type === 'bool') return 'Boolean'
  if (field.type === 'json') return 'JSON'
  if (field.type === 'date') return 'Date'
  return 'String'
}

function fieldDescription(field: SchemaField): string {
  const notes: string[] = []
  if (field.foreign_key) notes.push(`References \`${field.foreign_key.entity}.${field.foreign_key.field || 'id'}\`.`)
  switch (field.type) {
    case 'int':
      notes.push(`Integer${field.precision ? ` (${field.precision})` : ''}.`)
      break
    case 'double':
      notes.push('Decimal number.')
      break
    case 'bool':
      notes.push('Boolean value.')
      break
    case 'date':
      notes.push('Date or date-time, such as `2026-01-01` or `2026-01-01T12:00:00Z`.')
      break
    case 'json':
      notes.push('Any JSON value.')
      break
    case 'password':
      notes.push('Hashed before storage and never returned.')
      break
    case 'secret':
      notes.push('Encrypted at rest and returned as `********`.')
      break
    case 'file':
      notes.push(isMultiFile(field) ? 'Upload one or more files with `multipart/form-data`.' : 'Upload a file with `multipart/form-data`.')
      if (field.maxSelect && field.maxSelect > 1) notes.push(`Up to ${field.maxSelect} files.`)
      if (field.mimeTypes?.length) notes.push(`Allowed types: ${field.mimeTypes.map((type) => `\`${type}\``).join(', ')}.`)
      if (field.maxSize) notes.push(`Max size ${field.maxSize} bytes.`)
      if (field.protected) notes.push('Protected: downloads require authentication.')
      break
    default:
      if (!field.foreign_key) notes.push('Text value.')
  }
  const validator = validatorFor(field.constraints?.validator)
  if (validator) notes.push(validator.hint)
  const unit = isTextType(field.type) ? ' length' : ''
  const min = field.constraints?.min_value
  const max = field.constraints?.max_value
  if (min != null && min !== '') notes.push(`Min${unit} ${String(min)}.`)
  if (max != null && max !== '') notes.push(`Max${unit} ${String(max)}.`)
  const fallback = field.constraints?.default_value
  if (fallback !== undefined && fallback !== null && fallback !== '') notes.push(`Default \`${JSON.stringify(fallback)}\`.`)
  if (field.unique) notes.push('Must be unique.')
  if (field.hidden && field.type !== 'password') notes.push('Hidden from responses.')
  return notes.join(' ')
}

const param = (name: string, type: string, description: string, extra: Partial<DocParam> = {}): DocParam => ({ name, type, description, ...extra })
const table = (title: string, params: DocParam[]): DocTable => ({ title, params })
const ok = (status: number, data: unknown): DocResponse => ({ status: String(status), body: { status, data, error: '' } })
const fail = (status: number, error: string): DocResponse => ({ status: String(status), body: { status, data: {}, error } })

export function apiDocs(current: EntitySchema, origin = 'http://localhost:7070', viewColumns: SchemaField[] = []): DocSection[] {
  const name = current.name
  const base = `/api/v1/entities/${name}`
  const view = current.type === 'view'
  const fields = current.fields ?? []
  const visible = fields.filter((field) => !field.hidden && field.type !== 'password')
  const writable = fields.filter((field) => isWritableField(field) && !(current.type === 'auth' && field.name === 'email_verified'))
  const files = writable.filter((field) => field.type === 'file')
  const plain = writable.filter((field) => field.type !== 'file')
  const sample: Obj = Object.fromEntries(plain.map((field) => [field.name, sampleValue(field)]))
  const first = plain.find((field) => field.type !== 'password' && field.type !== 'secret') ?? plain[0]
  const patch: Obj = first ? { [first.name]: sampleValue(first) } : {}
  const relations = visible.filter((field) => field.foreign_key).map((field) => field.name)
  const expand = relations.join(',')
  const hasSecret = visible.some((field) => field.type === 'secret')
  const queryable = fields.length > 0

  const recordFields = queryable ? visible : viewColumns.length ? viewColumns : [{ id: 'id', name: 'id', type: 'string' }]
  const record: Obj = Object.fromEntries(recordFields.map((field) => [field.name, storedValue(field)]))

  const candidates = [...visible.filter(isWritableField), ...visible.filter((field) => !isWritableField(field) && !field.primary_key)]
  const filterField = candidates.find((field) => operatorsFor(field).includes('eq')) ?? visible.find((field) => operatorsFor(field).length > 0)
  const filter = filterField ? filterExample(filterField) : undefined
  const sortField = visible.find((field) => field.name === 'created' && canSort(field)) ?? visible.find(canSort)
  const sort = sortField ? `${sortField.name}:desc` : ''
  const projection = ['id', ...candidates.filter((field) => field.name !== 'id').slice(0, 2).map((field) => field.name)].join(',')

  const E = `mb.entity(${q(name)})`
  const A = `mb.auth(${q(name)})`
  const N = q(name)

  function examples(calls: Call[]): Record<DocLang, string> {
    const block = (comment: string, lines: string[]) => calls.map((call, index) => `${comment} ${call.comment}\n${lines[index]}`).join('\n\n')
    const js = calls.map((call) => (call.result ? `const ${call.result} = await ${call.js};` : `await ${call.js};`))
    const py = calls.map((call) => (call.result ? `${call.result} = ${call.py}` : call.py))
    const go = calls.map((call) => (call.goVoid ? `err := ${call.go}` : `${call.result ?? '_'}, err := ${call.go}`))
    // Only the first Go call can declare err.
    const goLines = go.map((line, index) => (index > 0 && line.startsWith('err :=') ? line.replace('err :=', 'err =') : index > 0 && line.startsWith('_, err :=') ? line.replace('_, err :=', '_, err =') : line))
    return {
      js: `import { MantisBase } from "mantisbase-sdk";\n\nconst mb = new MantisBase(${q(origin)});\n\n${block('//', js)}`,
      python: `from mantisbase_sdk import MantisBase\n\nmb = MantisBase(${q(origin)})\n\n${block('#', py)}`,
      go: `import mb "github.com/koaleygroup/mantisbase-sdk-go"\n\nc := mb.New(${q(origin)})\nctx := context.Background()\n\n${block('//', goLines)}`,
      curl: block('#', calls.map((call) => call.http)),
    }
  }

  const rule = (key: keyof EntityRules) => current.rules?.[key]
  const needsAuth = (key: keyof EntityRules) => rule(key)?.mode !== 'public'
  function access(key: keyof EntityRules): string {
    const value = rule(key)
    const mode = value?.mode ?? ''
    if (mode === 'public') return 'Public. Anyone can call this endpoint.'
    if (mode === 'auth') return value?.entity ? `Requires a signed-in \`${value.entity}\` user or an admin.` : 'Requires a signed-in user or an admin.'
    if (mode === 'custom') return `Requires the custom \`${key}\` rule to pass: \`${value?.expr || '(empty)'}\`.`
    return 'Requires an admin.'
  }
  const authErrors = (key: keyof EntityRules): DocResponse[] => {
    if (!needsAuth(key)) return []
    if (!rule(key)?.mode) return [fail(401, 'Admin auth required to access this resource!'), fail(403, 'Admin auth required to access this resource.')]
    return [fail(401, 'Auth required to access this resource!'), fail(403, 'Access denied!')]
  }
  const http = (method: string, path: string, opts: CurlOpts = {}) => curl(origin, method, path, opts)
  const idTable = table('Path params', [param('id', 'String', 'ID of the record.', { required: true })])

  const readParams = (): DocParam[] => {
    const out: DocParam[] = []
    if (queryable) out.push(param('fields', 'String', 'Comma-separated columns to return. `id` is always included.', { example: projection }))
    if (relations.length) {
      out.push(param('expand', 'String', 'Comma-separated foreign-key fields to replace with the related record, one level deep. The stored ID is kept when the caller cannot read the related record.', { example: expand }))
    }
    if (hasSecret) out.push(param('decrypt_secrets', 'Boolean', 'Admin only. Pass `1` to return decrypted `secret` values.'))
    return out
  }
  const readTables = () => (readParams().length ? [table('?query params', readParams())] : [])

  const sections: DocSection[] = []

  // List
  const listOpts: Obj = { limit: 50 }
  if (filter) listOpts.filter = filter
  if (sort) listOpts.sort = sort
  if (expand) listOpts.expand = expand
  const pyList = Object.entries(listOpts).map(([key, value]) => `  ${key}=${literal('python', value, 2)},`).join('\n')
  const goList = Object.entries(listOpts).map(([key, value]) => `  ${key[0].toUpperCase()}${key.slice(1)}: ${literal('go', value, 2)},`).join('\n')
  const listQuery = Object.entries(listOpts).map(([key, value]): [string, string] => [key, multipartValue(value)])
  const listParams: DocParam[] = [
    param('limit', 'Number', 'Maximum number of records to return, from 1 to 500. Defaults to 50.'),
    param('after', 'String', queryable
      ? 'Cursor from the previous response. Send the same `filter` and `sort` to fetch the next page.'
      : 'Cursor from the previous response. Send it to fetch the next page.'),
  ]
  if (queryable) {
    listParams.push(
      param('filter', 'JSON', 'URL-encoded JSON object of field filters. A plain value means equality. Operators: `eq`, `ne`, `gt`, `gte`, `lt`, `lte`, `in` (up to 100 values), `like` (string and single-file fields), and `null`.', {
        example: filter ? JSON.stringify(filter, null, 2) : undefined,
      }),
      param('sort', 'String', 'Comma-separated `field:asc` or `field:desc` keys, up to 5. Defaults to `id:asc`, and `id` is always the final tie-break.', { example: sort || undefined }),
      ...readParams(),
    )
  }
  const listExamples = examples([
    {
      comment: 'Fetch one page of records.',
      result: 'page',
      js: `${E}.list(${literal('js', listOpts)})`,
      py: `${E}.get_list(\n${pyList}\n)`,
      go: `c.List(ctx, ${N}, mb.ListOptions{\n${goList}\n})`,
      http: '',
    },
    {
      comment: 'Fetch every record across all pages.',
      result: 'records',
      js: `${E}.getFullList(${sort ? literal('js', { sort }) : ''})`,
      py: `${E}.get_full_list(${sort ? `sort=${q(sort)}` : ''})`,
      go: `c.GetFullList(ctx, ${N}, mb.ListOptions{${sort ? `Sort: ${q(sort)}` : ''}})`,
      http: '',
    },
  ])
  listExamples.curl = [
      `# Fetch one page of records.\n${http('GET', base, { auth: needsAuth('list'), query: listQuery })}`,
      `# Fetch the next page with the cursor from the previous response.\n${http('GET', base, { auth: needsAuth('list'), query: [...listQuery, ['after', 'CURSOR']] })}`,
    ].join('\n\n')
  sections.push({
    id: 'list',
    title: 'List/Search',
    group: 'records',
    description: queryable
      ? `Fetch a paginated list of ${name} records, with filtering and sorting.`
      : `Fetch a paginated list of ${name} records. View entities are read-only and support cursor pagination.`,
    examples: listExamples,
    endpoints: [
      {
        method: 'GET',
        path: base,
        access: access('list'),
        tables: [table('?query params', listParams)],
        responses: [
          ok(200, { items_count: 1, limit: 50, has_more: false, cursor: ID, items: [record] }),
          ...(queryable ? [fail(400, 'Unknown filter field `missing`.')] : []),
          ...authErrors('list'),
        ],
      },
    ],
  })

  // View
  sections.push({
    id: 'view',
    title: 'View',
    group: 'records',
    description: `Fetch a single ${name} record by ID.`,
    examples: examples([
      {
        comment: 'Fetch one record.',
        result: 'record',
        js: `${E}.getOne(${q(ID)}${expand ? `, ${literal('js', { expand })}` : ''})`,
        py: `${E}.get_one(${q(ID)}${expand ? `, expand=${q(expand)}` : ''})`,
        go: `c.Get(ctx, ${N}, ${q(ID)})`,
        http: http('GET', `${base}/${ID}${expand ? `?expand=${expand}` : ''}`, { auth: needsAuth('get') }),
      },
    ]),
    endpoints: [
      {
        method: 'GET',
        path: `${base}/:id`,
        access: access('get'),
        tables: [idTable, ...readTables()],
        responses: [ok(200, record), fail(404, 'Resource not found!'), ...authErrors('get')],
      },
    ],
  })

  if (!view) {
    const bodyParams = (create: boolean): DocParam[] => {
      const out = writable.map((field) =>
        param(field.name, fieldType(field), fieldDescription(field), { required: create && Boolean(field.required) }),
      )
      if (!create) {
        for (const field of files.filter(isMultiFile)) {
          out.push(param(`${field.name}+`, 'File[]', `Append files to \`${field.name}\`.`))
          out.push(param(`${field.name}-`, 'String[]', `Remove the listed stored filenames from \`${field.name}\`.`))
        }
        if (current.type === 'auth') out.push(param('email_verified', 'Boolean', 'Admin only. Ignored for other callers.'))
      }
      return out
    }
    const bodyNote = files.length
      ? 'Send `application/json`, or `multipart/form-data` when uploading files.'
      : 'Send the body as `application/json`.'

    sections.push({
      id: 'create',
      title: 'Create',
      group: 'records',
      description: `Create a new ${name} record.`,
      examples: examples([
        {
          comment: 'Create a record.',
          result: 'record',
          js: `${E}.create(${literal('js', sample)})`,
          py: `${E}.create(${literal('python', sample)})`,
          go: `c.Create(ctx, ${N}, ${literal('go', sample)})`,
          http: http('POST', base, { auth: needsAuth('add'), body: sample }),
        },
      ]),
      endpoints: [
        {
          method: 'POST',
          path: base,
          access: access('add'),
          note: bodyNote,
          tables: writable.length ? [table('Body params', bodyParams(true))] : [],
          responses: [ok(201, record), fail(400, 'Unknown field named `missing`!'), ...authErrors('add')],
        },
      ],
    })

    sections.push({
      id: 'update',
      title: 'Update',
      group: 'records',
      description: `Update fields on an existing ${name} record. Omitted fields keep their current values.`,
      examples: examples([
        {
          comment: 'Update a record.',
          result: 'record',
          js: `${E}.update(${q(ID)}, ${literal('js', patch)})`,
          py: `${E}.update(${q(ID)}, ${literal('python', patch)})`,
          go: `c.Update(ctx, ${N}, ${q(ID)}, ${literal('go', patch)})`,
          http: http('PATCH', `${base}/${ID}`, { auth: needsAuth('update'), body: patch }),
        },
      ]),
      endpoints: [
        {
          method: 'PATCH',
          path: `${base}/:id`,
          access: access('update'),
          note: bodyNote,
          tables: [idTable, ...(bodyParams(false).length ? [table('Body params', bodyParams(false))] : [])],
          responses: [ok(200, record), fail(400, 'Unknown field named `missing`!'), ...authErrors('update')],
        },
      ],
    })

    sections.push({
      id: 'delete',
      title: 'Delete',
      group: 'records',
      description: `Delete a ${name} record${files.length ? ' and its stored files' : ''}.`,
      examples: examples([
        {
          comment: 'Delete a record.',
          js: `${E}.delete(${q(ID)})`,
          py: `${E}.delete(${q(ID)})`,
          go: `c.Delete(ctx, ${N}, ${q(ID)})`,
          goVoid: true,
          http: http('DELETE', `${base}/${ID}`, { auth: needsAuth('delete') }),
        },
      ]),
      endpoints: [
        {
          method: 'DELETE',
          path: `${base}/:id`,
          access: access('delete'),
          tables: [idTable],
          responses: [{ status: '204', text: 'No content.' }, ...authErrors('delete')],
        },
      ],
    })

    if (files.length) {
      const file = files[0]
      const gallery = files.find(isMultiFile)
      const formFields = Object.entries(sample).map(([key, value]): [string, string] => [key, multipartValue(value)])
      const jsForm = [
        'const form = new FormData();',
        ...formFields.map(([key, value]) => `form.set(${q(key)}, ${q(value)});`),
        `form.set(${q(file.name)}, file); // a File from an <input type="file">`,
        `const record = await ${E}.create(form);`,
      ].join('\n')
      const goFields = formFields.length ? `map[string]string{\n${formFields.map(([key, value]) => `  ${q(key)}: ${q(value)},`).join('\n')}\n}` : 'nil'
      const fileUrl = `/api/v1/files/${name}`
      const rules = { get: { mode: 'auth' } }
      const out = examples([
        {
          comment: 'Download a stored file.',
          result: 'content',
          js: `mb.files.get(${N}, ${q(FILE)})`,
          py: `mb.files.get(${N}, ${q(FILE)})`,
          go: `c.GetFile(ctx, ${N}, ${q(FILE)})`,
          http: http('GET', `${fileUrl}/${FILE}`, { auth: needsAuth('get') || Boolean(file.protected) }),
        },
        ...(gallery
          ? [
              {
                comment: `Remove a stored file from ${gallery.name}.`,
                js: `${E}.update(${q(ID)}, ${literal('js', { [`${gallery.name}-`]: [FILE] })})`,
                py: `${E}.update(${q(ID)}, ${literal('python', { [`${gallery.name}-`]: [FILE] })})`,
                go: `c.Update(ctx, ${N}, ${q(ID)}, ${literal('go', { [`${gallery.name}-`]: [FILE] })})`,
                http: http('PATCH', `${base}/${ID}`, { auth: needsAuth('update'), body: { [`${gallery.name}-`]: [FILE] } }),
              },
            ]
          : []),
        {
          comment: `Clear ${file.name}.`,
          js: `${E}.update(${q(ID)}, ${literal('js', { [file.name]: null })})`,
          py: `${E}.update(${q(ID)}, ${literal('python', { [file.name]: null })})`,
          go: `c.Update(ctx, ${N}, ${q(ID)}, ${literal('go', { [file.name]: null })})`,
          http: http('PATCH', `${base}/${ID}`, { auth: needsAuth('update'), body: { [file.name]: null } }),
        },
        {
          comment: 'Override the access rules of one file.',
          js: `mb.files.patchRules(${N}, ${q(FILE)}, ${literal('js', rules)})`,
          py: `mb.files.patch_rules(${N}, ${q(FILE)}, ${literal('python', rules)})`,
          go: `c.PatchFileRules(ctx, ${N}, ${q(FILE)}, ${literal('go', rules)})`,
          http: http('PATCH', `${fileUrl}/${FILE}`, { auth: true, body: rules }),
        },
      ])
      const upload = (lang: DocLang, snippet: string) => {
        const marker = lang === 'python' || lang === 'curl' ? '# Download' : '// Download'
        const comment = lang === 'python' || lang === 'curl' ? '#' : '//'
        out[lang] = out[lang].replace(marker, `${comment} Create a record with a file upload.\n${snippet}\n\n${marker}`)
      }
      upload('js', jsForm)
      upload('python', `with open("image.png", "rb") as f:\n  record = ${E}.create(\n    ${literal('python', sample, 4)},\n    files={${q(file.name)}: ("image.png", f.read(), "image/png")},\n  )`)
      upload('go', `data, _ := os.ReadFile("image.png")\nrecord, _ := c.CreateMultipart(ctx, ${N}, ${goFields}, map[string][]byte{\n  ${q(file.name)}: data,\n})`)
      upload('curl', http('POST', base, { auth: needsAuth('add'), form: [...formFields, [file.name, '@/path/to/image.png']] }))
      const filePath = table('Path params', [param('file', 'String', 'Stored filename returned in the record.', { required: true })])
      sections.push({
        id: 'files',
        title: 'Files',
        group: 'records',
        description: `Upload, download, and secure files attached to ${name} records.`,
        examples: out,
        endpoints: [
          {
            method: 'POST',
            path: base,
            access: access('add'),
            note: 'Send `multipart/form-data`. Use `PATCH` on a record to replace a file.',
            tables: [table('Form params', files.map((field) => param(field.name, fieldType(field), fieldDescription(field), { required: Boolean(field.required) })))],
            responses: [ok(201, record), fail(413, 'File exceeds the maximum allowed size.'), fail(415, 'File extension is not allowed.')],
          },
          {
            method: 'GET',
            path: `${fileUrl}/:file`,
            access: `Follows the file's get rule, which defaults to the entity get rule. ${access('get')}`,
            tables: [filePath],
            responses: [{ status: '200', text: 'The file contents.' }, fail(404, 'File not found!')],
          },
          {
            method: 'PATCH',
            path: `${fileUrl}/:file`,
            access: 'Requires the file owner or an admin.',
            tables: [
              filePath,
              table(
                'Body params',
                ['get', 'update', 'delete'].map((key) =>
                  param(key, 'Object', `Access rule for ${key}. Custom expressions can read the owning record as \`@record\`.`, {
                    example: key === 'get' ? JSON.stringify({ mode: 'auth' }) : undefined,
                  }),
                ),
              ),
            ],
            responses: [ok(200, { filename: FILE, rules: { get: { mode: 'auth' }, update: {}, delete: {} } }), fail(403, 'Access denied!')],
          },
        ],
      })
    }

    const batch = `/api/v1/batch/entities/${name}`
    const batchNote = `Up to 100 items per request.${files.length ? ' File fields are not accepted.' : ''}`
    const batchItem = (status: number) => ok(status, { items: [{ status, data: record, error: '' }], ok: 1, failed: 0 })
    const batchPartial: DocResponse = {
      status: '207',
      body: {
        status: 207,
        data: { items: [{ status: 200, data: record, error: '' }, { status: 404, id: 'MISSING_ID', data: {}, error: 'Resource not found!' }], ok: 1, failed: 1 },
        error: 'One or more batch items failed.',
      },
    }
    sections.push({
      id: 'batch',
      title: 'Batch',
      group: 'records',
      description: `Create, update, or delete many ${name} records in one request.`,
      examples: examples([
        {
          comment: 'Create many records.',
          result: 'created',
          js: `${E}.batchCreate(${literal('js', [sample])})`,
          py: `${E}.batch_create(${literal('python', [sample])})`,
          go: `c.BatchCreate(ctx, ${N}, ${literal('go', [sample])})`,
          http: http('POST', batch, { auth: needsAuth('add'), body: [sample] }),
        },
        {
          comment: 'Update many records.',
          result: 'updated',
          js: `${E}.batchUpdate(${literal('js', [{ id: ID, ...patch }])})`,
          py: `${E}.batch_update(${literal('python', [{ id: ID, ...patch }])})`,
          go: `c.BatchUpdate(ctx, ${N}, ${literal('go', [{ id: ID, ...patch }])})`,
          http: http('PATCH', batch, { auth: needsAuth('update'), body: [{ id: ID, ...patch }] }),
        },
        {
          comment: 'Delete many records.',
          result: 'deleted',
          js: `${E}.batchDelete(${literal('js', [ID])})`,
          py: `${E}.batch_delete(${literal('python', [ID])})`,
          go: `c.BatchDelete(ctx, ${N}, ${literal('go', [ID])})`,
          http: http('DELETE', batch, { auth: needsAuth('delete'), body: [ID] }),
        },
      ]),
      endpoints: [
        {
          method: 'POST',
          path: batch,
          access: access('add'),
          note: batchNote,
          tables: [table('Body', [param('[]', 'Object[]', 'Array of records with the same fields as Create.', { required: true })])],
          responses: [batchItem(201), fail(400, 'Batch body must be a JSON array.')],
        },
        {
          method: 'PATCH',
          path: batch,
          access: access('update'),
          note: batchNote,
          tables: [table('Body', [param('[]', 'Object[]', 'Array of updates. Each item needs an `id` and the fields to change.', { required: true })])],
          responses: [batchItem(200), batchPartial],
        },
        {
          method: 'DELETE',
          path: batch,
          access: access('delete'),
          note: 'Up to 100 items per request.',
          tables: [table('Body', [param('[]', 'String[]', 'Array of record IDs.', { required: true })])],
          responses: [ok(200, { items: [{ status: 204, id: ID, error: '' }], ok: 1, failed: 0 })],
        },
      ],
    })

    const change: Obj = Object.fromEntries(Object.entries(record).filter(([key]) => visible.find((field) => field.name === key)?.type !== 'secret'))
    const topics = `\`${name}\` for every record or \`${name}:<id>\` for one record.`
    sections.push({
      id: 'realtime',
      title: 'Realtime',
      group: 'records',
      description: `Subscribe to live insert, update, and delete events for ${name} records.`,
      examples: {
        js: `import { MantisBase } from "mantisbase-sdk";\n\nconst mb = new MantisBase(${q(origin)});\n\n// Listen to every record over SSE.\n${E}.subscribe("*", (event) => {\n  console.log(event);\n});\n\n// Listen to a single record.\n${E}.subscribe(${q(ID)}, (event) => console.log(event));\n\n// Or use WebSocket.\n${E}.subscribeWs("*", (event) => console.log(event));\n\n// Stop listening.\n${E}.unsubscribe();`,
        python: `from mantisbase_sdk import MantisBase\n\nmb = MantisBase(${q(origin)})\n\n# Listen to every record over SSE.\n${E}.subscribe("*", lambda event: print(event))\n\n# Listen to a single record.\n${E}.subscribe(${q(ID)}, lambda event: print(event))\n\n# Or use WebSocket.\n${E}.subscribe_ws("*", lambda event: print(event))\n\n# Stop listening.\n${E}.unsubscribe()`,
        go: `import mb "github.com/koaleygroup/mantisbase-sdk-go"\n\nc := mb.New(${q(origin)})\n\n// Listen to every record over SSE.\nstop := c.Subscribe(${N}, func(event string, data any) {\n  fmt.Println(event, data)\n})\n\n// Listen to a single record.\nc.Subscribe(${q(`${name}:${ID}`)}, func(event string, data any) {\n  fmt.Println(event, data)\n})\n\n// Or use WebSocket.\nc.SubscribeWS(${N}, func(data any) { fmt.Println(data) })\n\n// Stop listening.\nstop()`,
        curl: `# Open an SSE stream.\n${http('GET', `/api/v1/realtime?topics=${name}`, { auth: needsAuth('list'), stream: true })}\n\n# Replace the topics of an open stream.\n${http('POST', '/api/v1/realtime', { auth: needsAuth('list'), body: { client_id: 'rt_sse_CLIENT_ID', topics: [name, `${name}:${ID}`] } })}`,
      },
      endpoints: [
        {
          method: 'GET',
          path: '/api/v1/realtime',
          access: `Entity topics use the list rule and record topics use the get rule. ${access('list')}`,
          note: 'Returns a `text/event-stream` of `connected`, `ping`, `change`, and `error` events.',
          tables: [
            table('?query params', [
              param('topics', 'String', `Comma-separated topics: ${topics}`),
              param('token', 'String', 'JWT or API key, as an alternative to the `Authorization` header.'),
            ]),
          ],
          responses: [
            { status: 'connected', body: { client_id: 'rt_sse_CLIENT_ID', topics: [name], timestamp: 1767268800 } },
            { status: 'change', body: { action: 'insert', entity: name, row_id: ID, topic: name, timestamp: 1767268800, data: change } },
            { status: 'delete', body: { action: 'delete', entity: name, row_id: ID, topic: name, timestamp: 1767268800, data: null } },
          ],
        },
        {
          method: 'POST',
          path: '/api/v1/realtime',
          access: 'Same access rules as the SSE stream.',
          tables: [
            table('Body params', [
              param('client_id', 'String', 'Session ID from the `connected` event.', { required: true }),
              param('topics', 'String[]', 'Topics to subscribe to. Replaces the current topics.', { required: true }),
              param('token', 'String', 'JWT or API key to upgrade a guest session.'),
            ]),
          ],
          responses: [ok(200, { client_id: 'rt_sse_CLIENT_ID', topics: [name], denied: [] })],
        },
        {
          method: 'WS',
          path: '/api/v1/realtime/ws',
          access: 'Same access rules as the SSE stream.',
          note: 'After connecting, send a `subscribe` message.',
          tables: [
            table('Subscribe message', [
              param('type', 'String', 'Must be `subscribe`.', { required: true }),
              param('topics', 'String[]', `Topics to subscribe to: ${topics}`, { required: true }),
              param('token', 'String', 'JWT or API key.'),
            ]),
          ],
          responses: [{ status: 'subscribed', body: { type: 'subscribed', topics: [name], denied: [] } }],
        },
      ],
    })
  }

  if (current.type === 'auth' && !current.system) {
    const auth = `/api/v1/auth/${name}`
    const flags = current.auth ?? {}
    const password = flags.password !== false
    const session = { token: TOKEN, user: record }
    const signedIn = `Requires a signed-in \`${name}\` user.`
    const anyone = 'Public. No token is needed.'
    const emailParam = param('email', 'String', 'Email address of the account.', { required: true })
    const verifiedNote = flags.requireEmailVerification ? ' Accounts must verify their email before signing in.' : ''
    const add = (section: Omit<DocSection, 'group'>) => sections.push({ ...section, group: 'auth' })

    add({
      id: 'methods',
      title: 'List auth methods',
      description: `List the sign-in methods enabled for ${name}.`,
      examples: examples([
        { comment: 'Read the enabled methods.', result: 'methods', js: `${A}.methods()`, py: `${A}.methods()`, go: `c.AuthMethods(ctx, ${N})`, http: http('GET', `${auth}/methods`) },
      ]),
      endpoints: [
        {
          method: 'GET',
          path: `${auth}/methods`,
          access: anyone,
          tables: [],
          responses: [ok(200, { password, otp: Boolean(flags.otp), oauth: Boolean(flags.oauth), requireEmailVerification: Boolean(flags.requireEmailVerification) })],
        },
      ],
    })

    if (password) {
      add({
        id: 'password',
        title: 'Auth with password',
        description: `Sign in a ${name} user with a password and receive a JWT.${verifiedNote}`,
        examples: examples([
          {
            comment: 'Sign in. The SDK stores the returned token.',
            result: 'auth',
            js: `${A}.login(${q(EMAIL)}, ${q(PASSWORD)})`,
            py: `${A}.login(${q(EMAIL)}, ${q(PASSWORD)})`,
            go: `c.Login(ctx, ${N}, ${q(EMAIL)}, ${q(PASSWORD)})`,
            http: http('POST', `${auth}/login`, { body: { identity: EMAIL, password: PASSWORD } }),
          },
        ]),
        endpoints: [
          {
            method: 'POST',
            path: `${auth}/login`,
            access: anyone,
            note: 'Rate limited to 5 attempts per minute per IP. Also sets an HttpOnly `mb_token` cookie.',
            tables: [
              table('Body params', [
                param('identity', 'String', 'Email address or user ID.', { required: true }),
                param('password', 'String', 'Account password.', { required: true }),
              ]),
            ],
            responses: [
              ok(200, session),
              fail(404, 'No user found for given `identity`, `password` & `entity` combination.'),
              fail(429, 'Rate limit exceeded. Maximum 5 requests per 60 seconds.'),
            ],
          },
        ],
      })
    }

    if (flags.oauth) {
      const providerPath = table('Path params', [param('provider', 'String', 'Provider name, such as `google` or `github`.', { required: true })])
      add({
        id: 'oauth',
        title: 'Auth with OAuth2',
        description: `Sign in a ${name} user through an enabled OAuth provider.${verifiedNote}`,
        examples: {
          js: `import { MantisBase } from "mantisbase-sdk";\n\nconst mb = new MantisBase(${q(origin)});\n\n// List providers.\nconst providers = await ${A}.oauthProviders();\n\n// Redirect the browser to the provider.\nwindow.location.href = ${A}.oauthAuthorizeUrl("google");\n\n// List and unlink linked accounts.\nconst accounts = await ${A}.oauthAccounts();\nawait ${A}.oauthUnlink("google");`,
          python: `from mantisbase_sdk import MantisBase\n\nmb = MantisBase(${q(origin)})\n\n# List providers.\nproviders = ${A}.oauth_providers()\n\n# Build the URL that starts sign-in.\nurl = ${A}.oauth_authorize_url("google")\n\n# List and unlink linked accounts.\naccounts = ${A}.oauth_accounts()\n${A}.oauth_unlink("google")`,
          go: `import mb "github.com/koaleygroup/mantisbase-sdk-go"\n\nc := mb.New(${q(origin)})\nctx := context.Background()\n\n// List providers.\nproviders, err := c.OAuthProviders(ctx, ${N})\n\n// Build the URL that starts sign-in.\nurl := c.OAuthAuthorizeURL(${N}, "google", "")\n\n// List and unlink linked accounts.\naccounts, err := c.OAuthAccounts(ctx, ${N})\nerr = c.OAuthUnlink(ctx, ${N}, "google")`,
          curl: [
            `# List providers.\n${http('GET', `${auth}/oauth/providers`)}`,
            `# Open this URL in a browser to start sign-in.\n# ${origin}${auth}/oauth/authorize/google`,
            `# Complete sign-in with the returned code.\n${http('GET', `${auth}/oauth/callback/google?code=CODE&state=STATE`)}`,
            `# List linked accounts.\n${http('GET', `${auth}/oauth/accounts`, { auth: true })}`,
            `# Unlink a provider.\n${http('DELETE', `${auth}/oauth/link/google`, { auth: true })}`,
          ].join('\n\n'),
        },
        endpoints: [
          {
            method: 'GET',
            path: `${auth}/oauth/providers`,
            access: anyone,
            tables: [],
            responses: [ok(200, [{ id: 'PROVIDER_ID', name: 'google', scopes: 'openid email profile', is_preset: true, enabled_for_entity: true }])],
          },
          {
            method: 'GET',
            path: `${auth}/oauth/authorize/:provider`,
            access: anyone,
            tables: [providerPath, table('?query params', [param('redirect_uri', 'String', 'Where the provider sends the user back. Defaults to the callback endpoint below.')])],
            responses: [{ status: '302', text: 'Redirects to the provider sign-in page.' }],
          },
          {
            method: 'GET',
            path: `${auth}/oauth/callback/:provider`,
            access: anyone,
            tables: [
              providerPath,
              table('?query params', [
                param('code', 'String', 'Authorization code from the provider.', { required: true }),
                param('state', 'String', 'State value returned by the provider.', { required: true }),
              ]),
            ],
            responses: [ok(200, { ...session, is_new_user: false }), fail(400, 'Missing code or state parameter')],
          },
          {
            method: 'GET',
            path: `${auth}/oauth/accounts`,
            access: signedIn,
            tables: [],
            responses: [ok(200, [{ id: 'LINK_ID', provider: 'google', provider_user_id: '1234567890', linked_at: STAMP }])],
          },
          {
            method: 'POST',
            path: `${auth}/oauth/link/:provider`,
            access: signedIn,
            tables: [
              providerPath,
              table('Body params', [
                param('code', 'String', 'Authorization code from the provider.', { required: true }),
                param('state', 'String', 'State value returned by the provider.', { required: true }),
              ]),
            ],
            responses: [ok(200, { ...session, is_new_user: false })],
          },
          {
            method: 'DELETE',
            path: `${auth}/oauth/link/:provider`,
            access: signedIn,
            tables: [providerPath],
            responses: [ok(200, { unlinked: true }), fail(404, 'Linked account not found')],
          },
        ],
      })
    }

    if (flags.otp) {
      add({
        id: 'otp',
        title: 'Auth with OTP',
        description: `Sign in a ${name} user with a one-time code sent by email.${verifiedNote}`,
        examples: examples([
          { comment: 'Email a sign-in code.', js: `${A}.requestOtp(${q(EMAIL)})`, py: `${A}.request_otp(${q(EMAIL)})`, go: `c.RequestOTP(ctx, ${N}, ${q(EMAIL)})`, http: http('POST', `${auth}/otp/request`, { body: { email: EMAIL } }) },
          {
            comment: 'Sign in with the code.',
            result: 'auth',
            js: `${A}.loginWithOtp(${q(EMAIL)}, "123456")`,
            py: `${A}.login_with_otp(${q(EMAIL)}, "123456")`,
            go: `c.LoginOTP(ctx, ${N}, ${q(EMAIL)}, "123456")`,
            http: http('POST', `${auth}/otp/login`, { body: { email: EMAIL, otp: '123456' } }),
          },
        ]),
        endpoints: [
          {
            method: 'POST',
            path: `${auth}/otp/request`,
            access: anyone,
            note: 'Codes expire after 10 minutes and allow 5 attempts. Requires SMTP.',
            tables: [table('Body params', [emailParam])],
            responses: [ok(200, { sent: true }), fail(400, 'Email service not configured. Set SMTP settings first.')],
          },
          {
            method: 'POST',
            path: `${auth}/otp/login`,
            access: anyone,
            tables: [table('Body params', [emailParam, param('otp', 'String', 'Six-digit code from the email.', { required: true })])],
            responses: [ok(200, session), fail(401, 'Invalid or expired sign-in code.')],
          },
        ],
      })
    }

    add({
      id: 'refresh',
      title: 'Auth refresh',
      description: `Refresh the JWT of the signed-in ${name} user.`,
      examples: examples([
        { comment: 'Refresh the current session.', result: 'auth', js: `${A}.refresh()`, py: `${A}.refresh()`, go: `c.Refresh(ctx, ${N})`, http: http('POST', `${auth}/refresh`, { auth: true }) },
        { comment: 'Check that the current token is still valid.', result: 'status', js: `${A}.verify()`, py: `${A}.verify()`, go: 'c.Verify(ctx)', http: http('GET', '/api/v1/auth/verify', { auth: true }) },
      ]),
      endpoints: [
        { method: 'POST', path: `${auth}/refresh`, access: signedIn, tables: [], responses: [ok(200, session), fail(401, 'Missing or invalid auth token')] },
        { method: 'GET', path: '/api/v1/auth/verify', access: 'Requires a JWT or API key.', tables: [], responses: [ok(200, { status: 'OK' }), fail(401, 'Token Verification Error')] },
      ],
    })

    add({
      id: 'logout',
      title: 'Logout',
      description: `Invalidate the current ${name} session.`,
      examples: examples([
        { comment: 'Sign out.', js: `${A}.logout()`, py: `${A}.logout()`, go: `c.Logout(ctx, ${N})`, goVoid: true, http: http('POST', `${auth}/logout`, { auth: true }) },
      ]),
      endpoints: [{ method: 'POST', path: `${auth}/logout`, access: signedIn, tables: [], responses: [ok(200, { logged_out: true })] }],
    })

    add({
      id: 'verification',
      title: 'Verification',
      description: `Verify the email address of a ${name} user.`,
      examples: examples([
        { comment: 'Email a verification link.', js: `${A}.requestVerification(${q(EMAIL)})`, py: `${A}.request_verification(${q(EMAIL)})`, go: `c.RequestVerification(ctx, ${N}, ${q(EMAIL)})`, http: http('POST', `${auth}/verify-email/request`, { body: { email: EMAIL } }) },
        { comment: 'Confirm the token from the email.', result: 'result', js: `${A}.confirmVerification("TOKEN")`, py: `${A}.confirm_verification("TOKEN")`, go: `c.ConfirmVerification(ctx, ${N}, "TOKEN")`, http: http('POST', `${auth}/verify-email`, { body: { token: 'TOKEN' } }) },
      ]),
      endpoints: [
        {
          method: 'POST',
          path: `${auth}/verify-email/request`,
          access: anyone,
          note: 'Links expire after 24 hours. Requires SMTP.',
          tables: [table('Body params', [emailParam])],
          responses: [ok(200, { sent: true })],
        },
        {
          method: 'POST',
          path: `${auth}/verify-email`,
          access: anyone,
          tables: [table('Body params', [param('token', 'String', 'Token from the verification email.', { required: true })])],
          responses: [ok(200, { verified: true }), fail(400, 'Invalid or expired verification link.')],
        },
      ],
    })

    if (password) {
      add({
        id: 'reset',
        title: 'Password reset',
        description: `Reset the password of a ${name} user by email.`,
        examples: examples([
          { comment: 'Email a password reset link.', js: `${A}.requestPasswordReset(${q(EMAIL)})`, py: `${A}.request_password_reset(${q(EMAIL)})`, go: `c.RequestPasswordReset(ctx, ${N}, ${q(EMAIL)})`, http: http('POST', `${auth}/password-reset/request`, { body: { email: EMAIL } }) },
          {
            comment: 'Set a new password with the token from the email.',
            result: 'result',
            js: `${A}.confirmPasswordReset("TOKEN", ${q(PASSWORD)})`,
            py: `${A}.confirm_password_reset("TOKEN", ${q(PASSWORD)})`,
            go: `c.ConfirmPasswordReset(ctx, ${N}, "TOKEN", ${q(PASSWORD)})`,
            http: http('POST', `${auth}/password-reset`, { body: { token: 'TOKEN', password: PASSWORD } }),
          },
        ]),
        endpoints: [
          {
            method: 'POST',
            path: `${auth}/password-reset/request`,
            access: anyone,
            note: 'Links expire after 1 hour. Requires SMTP.',
            tables: [table('Body params', [emailParam])],
            responses: [ok(200, { sent: true })],
          },
          {
            method: 'POST',
            path: `${auth}/password-reset`,
            access: anyone,
            note: 'A successful reset signs out existing sessions.',
            tables: [
              table('Body params', [
                param('token', 'String', 'Token from the reset email.', { required: true }),
                param('password', 'String', 'New password, at least 8 characters with no whitespace.', { required: true }),
              ]),
            ],
            responses: [ok(200, { reset: true }), fail(400, 'Invalid or expired password reset link.')],
          },
        ],
      })
    }

    const keyBody = { label: 'Mobile app', expires_at: '2027-01-01 00:00:00', permissions: [] }
    const keyMeta = { id: 'KEY_ID', entity_name: name, user_id: ID, label: 'Mobile app', permissions: [], created: STAMP, expires_at: '2027-01-01 00:00:00' }
    const keyAccess = `Requires a signed-in \`${name}\` user or an admin.`
    add({
      id: 'api-keys',
      title: 'API keys',
      description: `Create and revoke long-lived API keys for ${name} users.`,
      examples: examples([
        { comment: 'Create a key. The secret is returned only once.', result: 'created', js: `${A}.createApiKey(${literal('js', keyBody)})`, py: `${A}.create_api_key(${literal('python', keyBody)})`, go: `c.CreateEntityAPIKey(ctx, ${N}, ${literal('go', keyBody)})`, http: http('POST', `${auth}/api-keys`, { auth: true, body: keyBody }) },
        { comment: 'List keys.', result: 'keys', js: `${A}.listApiKeys()`, py: `${A}.list_api_keys()`, go: `c.ListEntityAPIKeys(ctx, ${N})`, http: http('GET', `${auth}/api-keys`, { auth: true }) },
        { comment: 'Revoke a key.', js: `${A}.deleteApiKey("KEY_ID")`, py: `${A}.delete_api_key("KEY_ID")`, go: `c.DeleteEntityAPIKey(ctx, ${N}, "KEY_ID")`, goVoid: true, http: http('DELETE', `${auth}/api-keys/KEY_ID`, { auth: true }) },
      ]),
      endpoints: [
        {
          method: 'POST',
          path: `${auth}/api-keys`,
          access: keyAccess,
          tables: [
            table('Body params', [
              param('label', 'String', 'Name for the key.'),
              param('expires_at', 'String', 'UTC expiry as `YYYY-MM-DD HH:MM:SS`. Leave empty for no expiry.'),
              param('permissions', 'Array', 'Capability strings that narrow the owner access. An empty array keeps the owner full access.'),
              param('user_id', 'String', 'Owner of the key. Required when an admin creates it.'),
            ]),
          ],
          responses: [ok(201, { ...keyMeta, key: 'mb_sk_...' }), fail(403, 'You can only manage your own API keys.')],
        },
        {
          method: 'GET',
          path: `${auth}/api-keys`,
          access: keyAccess,
          tables: [table('?query params', [param('user_id', 'String', 'Admin only. List the keys of one user.')])],
          responses: [ok(200, [{ ...keyMeta, last_used: null }])],
        },
        {
          method: 'DELETE',
          path: `${auth}/api-keys/:id`,
          access: keyAccess,
          tables: [table('Path params', [param('id', 'String', 'ID of the API key.', { required: true })])],
          responses: [ok(200, { deleted: true }), fail(404, 'API key not found')],
        },
      ],
    })
  }

  return sections
}
