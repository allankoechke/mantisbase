import { canSort, operatorsFor } from './query'
import { isMultiFile, isWritableField, type EntitySchema, type SchemaField } from './types'

const EMAIL = 'user@example.com'
const PASSWORD = 'Example-pass1'

function sampleValue(field: SchemaField): unknown {
  const fallback = field.constraints?.default_value
  if (fallback !== undefined && fallback !== null && fallback !== '') return fallback
  if (field.foreign_key) return `<${field.foreign_key.entity}.${field.foreign_key.field || 'id'}>`
  const validator = field.constraints?.validator?.replace(/^@/, '')
  if (validator === 'email' || field.name === 'email') return EMAIL
  if (field.name === 'avatar_url') return 'https://example.com/avatar.png'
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
      return {}
    case 'password':
      return PASSWORD
    case 'secret':
      return 'secret-value'
    default:
      return 'value'
  }
}

function json(value: unknown): string {
  return JSON.stringify(value, null, 2)
}

function request(method: string, path: string, body?: unknown): string {
  return body === undefined ? `${method} ${path}` : `${method} ${path}\n${json(body)}`
}

function filterExample(field: SchemaField): Record<string, unknown> {
  const ops = operatorsFor(field)
  const value = sampleValue(field)
  if (ops.includes('like') && !field.foreign_key) return { [field.name]: { like: '%value%' } }
  if ((field.type === 'int' || field.type === 'double' || field.type === 'date') && !field.foreign_key) {
    return { [field.name]: { gte: value } }
  }
  if (ops.includes('eq')) return { [field.name]: { eq: value } }
  return { [field.name]: { null: false } }
}

function multipartValue(value: unknown): string {
  return typeof value === 'object' ? JSON.stringify(value) : String(value)
}

function authDocs(schema: EntitySchema): string[] {
  const base = `/api/v1/auth/${schema.name}`
  const flags = schema.auth ?? {}
  const password = flags.password !== false
  const out = [
    request('GET', `${base}/methods`),
    `# Login methods: password ${password ? 'on' : 'off'}, OTP ${flags.otp ? 'on' : 'off'}, OAuth ${flags.oauth ? 'on' : 'off'}`,
  ]
  if (flags.requireEmailVerification) out.push('# Accounts must verify their email before logging in.')
  if (password) {
    out.push(request('POST', `${base}/login`, { identity: EMAIL, password: PASSWORD }))
    out.push(request('POST', `${base}/password-reset/request`, { email: EMAIL }))
    out.push(request('POST', `${base}/password-reset`, { token: '<token>', password: PASSWORD }))
  }
  if (flags.otp) {
    out.push(request('POST', `${base}/otp/request`, { email: EMAIL }))
    out.push(request('POST', `${base}/otp/login`, { email: EMAIL, otp: '123456' }))
  }
  if (flags.oauth) {
    out.push(request('GET', `${base}/oauth/providers`))
    out.push(request('GET', `${base}/oauth/authorize/:provider`))
    out.push(request('GET', `${base}/oauth/callback/:provider?code=<code>&state=<state>`))
    out.push(request('GET', `${base}/oauth/accounts`))
    out.push(request('POST', `${base}/oauth/link/:provider`, { code: '<code>', state: '<state>' }))
    out.push(request('DELETE', `${base}/oauth/link/:provider`))
  }
  out.push(request('POST', `${base}/verify-email/request`, { email: EMAIL }))
  out.push(request('POST', `${base}/verify-email`, { token: '<token>' }))
  out.push(`${request('POST', `${base}/refresh`)}\n${request('POST', `${base}/logout`)}`)
  out.push(request('GET', `${base}/api-keys?user_id=<id>`))
  out.push(request('POST', `${base}/api-keys`, { label: 'Mobile app', user_id: '<id>', expires_at: '2027-01-01 00:00:00', permissions: [] }))
  out.push(request('DELETE', `${base}/api-keys/:id`))
  return out
}

export function apiDocs(current: EntitySchema): string {
  const name = current.name
  const base = `/api/v1/entities/${name}`
  const view = current.type === 'view'
  const fields = current.fields ?? []
  const visible = fields.filter((field) => !field.hidden && field.type !== 'password')
  const writable = fields.filter((field) => isWritableField(field) && field.name !== 'email_verified')
  const files = writable.filter((field) => field.type === 'file')
  const plain = writable.filter((field) => field.type !== 'file')
  const sample = Object.fromEntries(plain.map((field) => [field.name, sampleValue(field)]))
  const first = plain[0]
  const patch = first ? { [first.name]: sampleValue(first) } : {}
  const relations = visible.filter((field) => field.foreign_key).map((field) => field.name)

  const sections: string[] = []
  const section = (title: string, entries: string[]) => sections.push([`## ${title}`, ...entries].join('\n\n'))

  if (current.has_api === false) sections.push('# has_api is off, so these routes are unavailable until API access is enabled.')

  const records = [request('GET', `${base}?limit=50`), request('GET', `${base}/:id`)]
  if (view) {
    records.push('# View entities are read-only.')
  } else {
    records.push(request('POST', base, sample), request('PATCH', `${base}/:id`, patch), request('DELETE', `${base}/:id`))
    if (fields.some((field) => field.type === 'secret')) {
      records.push(`# Admins can read decrypted secrets.\n${request('GET', `${base}/:id?decrypt_secrets=1`)}`)
    }
  }
  section('Records', records)

  const candidates = [...visible.filter(isWritableField), ...visible.filter((field) => !isWritableField(field) && !field.primary_key)]
  const filterField = candidates.find((field) => operatorsFor(field).includes('eq')) ?? visible.find((field) => operatorsFor(field).length > 0)
  const sortField = visible.find((field) => field.name === 'created' && canSort(field)) ?? visible.find(canSort)
  const projection = candidates.slice(0, 2).map((field) => field.name)
  const query = [`# Next page: pass the previous response's cursor as after.\n${request('GET', `${base}?limit=50&after=<cursor>`)}`]
  if (filterField) {
    query.push(`# URL-encode the filter JSON.\n${request('GET', `${base}?filter=${JSON.stringify(filterExample(filterField))}`)}`)
  } else if (view) {
    query.push(`# URL-encode the filter JSON.\n${request('GET', `${base}?filter={"<column>":{"eq":"value"}}`)}`)
  }
  query.push(request('GET', `${base}?sort=${sortField?.name ?? '<column>'}:desc&fields=${['id', ...(projection.length ? projection : ['<column>'])].join(',')}`))
  query.push('# Filter operators: eq, ne, gt, gte, lt, lte, in, like, null.')
  section('Queries', query)

  if (relations.length > 0) {
    const expand = relations.join(',')
    section('Expand', [request('GET', `${base}?expand=${expand}`), request('GET', `${base}/:id?expand=${expand}`)])
  }

  if (!view) {
    const batch = `/api/v1/batch/entities/${name}`
    section('Batch', [
      `# Up to 100 items per request.${files.length ? ' File fields are not accepted.' : ''}`,
      request('POST', batch, [sample]),
      request('PATCH', batch, [{ id: '<id>', ...patch }]),
      request('DELETE', batch, ['<id>']),
    ])
  }

  if (files.length > 0) {
    const form = [
      ...Object.entries(sample).map(([key, value]) => `${key}=${multipartValue(value)}`),
      ...files.map((field) => `${field.name}=@/path/to/file`),
    ]
    const entries = [`POST ${base}\nContent-Type: multipart/form-data\n\n${form.join('\n')}`]
    const gallery = files.find(isMultiFile)
    if (gallery) {
      entries.push(
        `# Append to ${gallery.name}.\nPATCH ${base}/:id\nContent-Type: multipart/form-data\n\n${gallery.name}+=@/path/to/file`,
        `# Remove stored files from ${gallery.name}.\n${request('PATCH', `${base}/:id`, { [`${gallery.name}-`]: ['<filename>'] })}`,
      )
    }
    entries.push(`# Clear ${files[0].name}.\n${request('PATCH', `${base}/:id`, { [files[0].name]: null })}`)
    entries.push(request('GET', `/api/v1/files/${name}/<filename>`))
    section('Files', entries)
    section('File rules', [
      '# Override get, update, or delete for one file. Custom expressions can read @record.',
      request('PATCH', `/api/v1/files/${name}/<filename>`, { get: { mode: 'auth' } }),
    ])
  }

  if (!view) {
    section('Realtime', [
      request('GET', `/api/v1/realtime?topics=${name}`),
      request('POST', '/api/v1/realtime', { client_id: '<client_id>', topics: [name, `${name}:<id>`] }),
      `WS /api/v1/realtime/ws\n${json({ type: 'subscribe', topics: [name] })}`,
    ])
  }

  if (current.type === 'auth') section('Auth', authDocs(current))

  return sections.join('\n\n\n')
}
