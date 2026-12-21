import type { EntitySchema } from './types'

export function apiDocs(current: EntitySchema): string {
  const sample: Record<string, unknown> = {}
  for (const field of current.fields ?? []) {
    if (field.system || field.writable === false) continue
    sample[field.name] = field.type === 'bool' ? true : field.type === 'int' ? 1 : field.type === 'json' ? {} : 'value'
  }
  return [
    `GET /api/v1/entities/${current.name}?limit=50`,
    `GET /api/v1/entities/${current.name}/:id`,
    current.type === 'view' ? '# view entities are read-only' : `POST /api/v1/entities/${current.name}`,
    current.type === 'view' ? '' : JSON.stringify(sample, null, 2),
    current.type === 'view' ? '' : `PATCH /api/v1/entities/${current.name}/:id`,
    current.type === 'view' ? '' : `DELETE /api/v1/entities/${current.name}/:id`,
  ]
    .filter(Boolean)
    .join('\n')
}
