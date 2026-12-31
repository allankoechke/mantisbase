export type MetricSample = { name: string; labels: Record<string, string>; value: number }

export type MetricFamily = { name: string; help: string; type: string; samples: MetricSample[] }

export type RouteMetric = {
  key: string
  method: string
  route: string
  requests: number
  clientErrors: number
  serverErrors: number
  statuses: [string, number][]
  average: number | null
  p95: number | null
}

export type MetricsSummary = {
  families: MetricFamily[]
  routes: RouteMetric[]
  requests: number
  clientErrors: number
  serverErrors: number
  average: number | null
  database: string
}

const SAMPLE = /^([a-zA-Z_:][\w:]*)(?:\{(.*)\})?\s+(\S+)/
const LABEL = /([a-zA-Z_]\w*)="((?:\\.|[^"\\])*)"/g

function parseValue(raw: string): number {
  if (raw === '+Inf') return Infinity
  if (raw === '-Inf') return -Infinity
  return Number(raw)
}

export function parseMetrics(text: string): MetricFamily[] {
  const families = new Map<string, MetricFamily>()
  const family = (name: string) => {
    let found = families.get(name)
    if (!found) {
      found = { name, help: '', type: 'untyped', samples: [] }
      families.set(name, found)
    }
    return found
  }

  for (const raw of text.split('\n')) {
    const line = raw.trim()
    if (!line) continue
    if (line.startsWith('#')) {
      const meta = line.match(/^#\s+(HELP|TYPE)\s+(\S+)\s*(.*)$/)
      if (meta?.[1] === 'HELP') family(meta[2]).help = meta[3]
      if (meta?.[1] === 'TYPE') family(meta[2]).type = meta[3]
      continue
    }
    const match = line.match(SAMPLE)
    if (!match) continue
    const [, name, labelText, value] = match
    const labels: Record<string, string> = {}
    for (const [, key, label] of (labelText ?? '').matchAll(LABEL)) {
      labels[key] = label.replace(/\\(["\\n])/g, (_, char: string) => (char === 'n' ? '\n' : char))
    }
    const parent = name.replace(/_(bucket|sum|count)$/, '')
    const owner = !families.has(name) && families.get(parent)?.type === 'histogram' ? parent : name
    family(owner).samples.push({ name, labels, value: parseValue(value) })
  }
  return [...families.values()]
}

export function metricValue(families: MetricFamily[], name: string): number | null {
  const sample = families.find((item) => item.name === name)?.samples[0]
  return sample ? sample.value : null
}

type RouteDraft = RouteMetric & { counts: Map<string, number>; sum: number; count: number; buckets: [number, number][] }

function percentile(buckets: [number, number][], count: number, share: number): number | null {
  if (count === 0) return null
  const sorted = [...buckets].sort((a, b) => a[0] - b[0])
  return sorted.find(([, seen]) => seen >= count * share)?.[0] ?? null
}

export function summarizeMetrics(families: MetricFamily[]): MetricsSummary {
  const routes = new Map<string, RouteDraft>()
  const routeFor = (labels: Record<string, string>) => {
    const method = labels.method ?? ''
    const route = labels.route ?? ''
    const key = `${method} ${route}`
    let found = routes.get(key)
    if (!found) {
      found = {
        key, method, route, requests: 0, clientErrors: 0, serverErrors: 0, statuses: [], average: null, p95: null,
        counts: new Map(), sum: 0, count: 0, buckets: [],
      }
      routes.set(key, found)
    }
    return found
  }
  const samples = (name: string) => families.find((item) => item.name === name)?.samples ?? []

  for (const { labels, value } of samples('mantisbase_http_requests_total')) {
    const route = routeFor(labels)
    const status = labels.status ?? ''
    route.requests += value
    route.counts.set(status, (route.counts.get(status) ?? 0) + value)
    if (status.startsWith('4')) route.clientErrors += value
    if (status.startsWith('5')) route.serverErrors += value
  }

  for (const { name, labels, value } of samples('mantisbase_http_request_duration_seconds')) {
    const route = routeFor(labels)
    if (name.endsWith('_sum')) route.sum = value
    else if (name.endsWith('_count')) route.count = value
    else if (name.endsWith('_bucket')) route.buckets.push([parseValue(labels.le ?? ''), value])
  }

  const drafts = [...routes.values()]
  const sum = drafts.reduce((total, item) => total + item.sum, 0)
  const count = drafts.reduce((total, item) => total + item.count, 0)
  return {
    families,
    routes: drafts.map(({ counts, sum: total, count: seen, buckets, ...route }) => ({
      ...route,
      statuses: [...counts].sort((a, b) => a[0].localeCompare(b[0])),
      average: seen > 0 ? total / seen : null,
      p95: percentile(buckets, seen, 0.95),
    })),
    requests: drafts.reduce((total, item) => total + item.requests, 0),
    clientErrors: drafts.reduce((total, item) => total + item.clientErrors, 0),
    serverErrors: drafts.reduce((total, item) => total + item.serverErrors, 0),
    average: count > 0 ? sum / count : null,
    database: samples('mantisbase_database_info')[0]?.labels.type ?? '',
  }
}

export function formatSeconds(value: number | null): string {
  if (value === null || Number.isNaN(value)) return '—'
  if (!Number.isFinite(value)) return '∞'
  if (value === 0) return '0 ms'
  if (value < 0.001) return `${Math.round(value * 1e6)} µs`
  if (value < 1) return `${Number((value * 1000).toPrecision(3))} ms`
  return `${Number(value.toPrecision(3))} s`
}
