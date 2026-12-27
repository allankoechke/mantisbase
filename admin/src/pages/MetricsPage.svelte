<script lang="ts">
  import { onMount } from 'svelte'
  import { ApiError, apiGet, errorMessage } from '../lib/api'
  import CopyButton from '../lib/CopyButton.svelte'
  import IconBtn from '../lib/IconBtn.svelte'
  import { formatSeconds, metricValue, parseMetrics, summarizeMetrics, type MetricsSummary, type RouteMetric } from '../lib/metrics'
  import { settingsState } from '../lib/schemas.svelte'

  type SortKey = 'route' | 'requests' | 'errors' | 'average' | 'p95'
  type Card = { label: string; value: string; hint: string; bad?: boolean }

  let raw = $state('')
  let summary = $state<MetricsSummary | null>(null)
  let disabled = $state(false)
  let loading = $state(true)
  let error = $state('')
  let updated = $state('')
  let auto = $state(false)
  let showRaw = $state(false)
  let search = $state('')
  let sortKey = $state<SortKey>('requests')
  let desc = $state(true)

  const KNOWN = new Set([
    'mantisbase_sse_connections', 'mantisbase_inflight_requests', 'mantisbase_change_log_rows', 'mantisbase_pool_size',
    'mantisbase_pool_checkouts', 'mantisbase_pool_checkout_wait_seconds', 'mantisbase_bcrypt_seconds',
    'mantisbase_access_rule_seconds', 'mantisbase_http_requests_total', 'mantisbase_http_request_duration_seconds',
    'mantisbase_database_info',
  ])

  const count = (value: number | null) => (value === null ? '—' : value.toLocaleString())

  const cards = $derived.by((): Card[] => {
    if (!summary) return []
    const families = summary.families
    const value = (name: string) => metricValue(families, `mantisbase_${name}`)
    const help = (name: string) => families.find((item) => item.name === `mantisbase_${name}`)?.help ?? ''
    const sseLimit = settingsState.value?.realtimeMaxSseConnections
    const errors = summary.clientErrors + summary.serverErrors
    const rate = summary.requests > 0 ? `${((errors / summary.requests) * 100).toFixed(1)}%` : '0%'
    return [
      { label: 'Requests', value: count(summary.requests), hint: help('http_requests_total') },
      { label: 'Errors', value: count(errors), hint: `${rate} of requests: ${summary.clientErrors} 4xx, ${summary.serverErrors} 5xx`, bad: summary.serverErrors > 0 },
      { label: 'Average latency', value: formatSeconds(summary.average), hint: help('http_request_duration_seconds') },
      { label: 'In-flight requests', value: count(value('inflight_requests')), hint: help('inflight_requests') },
      { label: 'SSE connections', value: `${count(value('sse_connections'))}${sseLimit ? ` / ${sseLimit}` : ''}`, hint: help('sse_connections') },
      { label: 'Change log rows', value: count(value('change_log_rows')), hint: help('change_log_rows') },
      { label: 'Database', value: summary.database || '—', hint: help('database_info') },
      { label: 'Pool size', value: count(value('pool_size')), hint: help('pool_size') },
      { label: 'Pool checkouts', value: count(value('pool_checkouts')), hint: help('pool_checkouts') },
      { label: 'Pool wait', value: formatSeconds(value('pool_checkout_wait_seconds')), hint: help('pool_checkout_wait_seconds') },
      { label: 'Bcrypt time', value: formatSeconds(value('bcrypt_seconds')), hint: help('bcrypt_seconds') },
      { label: 'Access rule time', value: formatSeconds(value('access_rule_seconds')), hint: help('access_rule_seconds') },
    ]
  })

  const others = $derived(summary?.families.filter((item) => !KNOWN.has(item.name)) ?? [])

  function sortValue(route: RouteMetric): number | string {
    if (sortKey === 'route') return route.route
    if (sortKey === 'errors') return route.clientErrors + route.serverErrors
    return route[sortKey] ?? -1
  }

  const routes = $derived.by(() => {
    const term = search.trim().toLowerCase()
    const items = (summary?.routes ?? []).filter((route) => !term || route.key.toLowerCase().includes(term))
    return items.sort((a, b) => {
      const left = sortValue(a)
      const right = sortValue(b)
      const order = typeof left === 'string' ? left.localeCompare(String(right)) : left - Number(right)
      return desc ? -order : order
    })
  })

  function sortBy(key: SortKey) {
    if (sortKey === key) desc = !desc
    else {
      sortKey = key
      desc = key !== 'route'
    }
  }

  async function load() {
    loading = true
    try {
      const text = String((await apiGet<string | null>('/api/v1/metrics')) ?? '')
      raw = text
      summary = summarizeMetrics(parseMetrics(text))
      disabled = false
      error = ''
      updated = new Date().toLocaleTimeString()
    } catch (err) {
      if (err instanceof ApiError && err.status === 404) {
        disabled = true
        summary = null
        error = ''
      } else {
        error = errorMessage(err, 'Could not load metrics.')
      }
    } finally {
      loading = false
    }
  }

  onMount(() => {
    void load()
  })

  $effect(() => {
    if (!auto) return
    const timer = setInterval(() => {
      if (!document.hidden && !loading) void load()
    }, 5000)
    return () => clearInterval(timer)
  })
</script>

{#snippet header(key: SortKey, label: string)}
  <th aria-sort={sortKey === key ? (desc ? 'descending' : 'ascending') : 'none'}>
    <button class="sort" type="button" onclick={() => sortBy(key)}>
      {label}{sortKey === key ? (desc ? ' ↓' : ' ↑') : ''}
    </button>
  </th>
{/snippet}

<section class="sys-page">
  {#if disabled}
    <div class="card pad off">
      <h3>Metrics are turned off</h3>
      <p>
        Start the server with <code>mantisbase serve --metrics</code> or set <code>MB_METRICS=1</code> to enable
        <code>/api/v1/metrics</code>.
      </p>
      <div><button class="ghost" type="button" disabled={loading} onclick={load}>Check again</button></div>
    </div>
  {:else}
    <div class="toolbar">
      <input class="search" type="search" placeholder="Filter routes" aria-label="Filter routes" bind:value={search} />
      {#if updated}<span class="muted">Updated {updated}</span>{/if}
      <span class="spacer"></span>
      <label class="check"><input type="checkbox" bind:checked={auto} /> Refresh every 5s</label>
      <button class="ghost" type="button" aria-pressed={showRaw} onclick={() => (showRaw = !showRaw)}>{showRaw ? 'Hide raw' : 'Show raw'}</button>
      <IconBtn icon="reload" label="Reload" onclick={load} />
    </div>

    {#if error}<p class="notice bad">{error}</p>{/if}

    {#if !summary}
      {#if loading}<p class="muted">Loading metrics…</p>{/if}
    {:else}
      {#if showRaw}
        <div class="card pad off">
          <div class="toolbar"><h3>Prometheus output</h3><span class="spacer"></span><CopyButton value={raw} /></div>
          <pre class="code-block">{raw}</pre>
        </div>
      {/if}

      <div class="cards">
        {#each cards as card (card.label)}
          <div class="card metric" title={card.hint}>
            <span class="hint-text">{card.label}</span>
            <strong class={[card.bad && 'bad']}>{card.value}</strong>
            <span class="hint-text detail">{card.hint}</span>
          </div>
        {/each}
      </div>

      <h3>Routes</h3>
      <div class="table-card">
        <table>
          <thead>
            <tr>
              <th>Method</th>
              {@render header('route', 'Route')}
              {@render header('requests', 'Requests')}
              {@render header('errors', 'Errors')}
              <th>Statuses</th>
              {@render header('average', 'Average')}
              {@render header('p95', 'p95')}
            </tr>
          </thead>
          <tbody>
            {#each routes as route (route.key)}
              <tr>
                <td><span class="badge">{route.method}</span></td>
                <td class="mono">{route.route}</td>
                <td>{count(route.requests)}</td>
                <td class={[route.serverErrors > 0 && 'bad']}>{count(route.clientErrors + route.serverErrors)}</td>
                <td>
                  <span class="statuses">
                    {#each route.statuses as [status, total] (status)}
                      <span class={['badge', status.startsWith('5') && 'bad', status.startsWith('2') && 'ok']}>{status} × {total}</span>
                    {/each}
                  </span>
                </td>
                <td>{formatSeconds(route.average)}</td>
                <td title="Upper bound of the histogram bucket holding the 95th percentile">
                  {route.p95 === null ? '—' : Number.isFinite(route.p95) ? `≤ ${formatSeconds(route.p95)}` : '> 10 s'}
                </td>
              </tr>
            {:else}
              <tr><td colspan="7">{summary.routes.length ? 'No routes match this filter.' : 'No requests recorded yet.'}</td></tr>
            {/each}
          </tbody>
        </table>
      </div>

      {#if others.length > 0}
        <h3>Other metrics</h3>
        <div class="table-card">
          <table>
            <tbody>
              {#each others as family (family.name)}
                {#each family.samples as sample, index (index)}
                  <tr>
                    <td class="mono" title={family.help}>{sample.name}</td>
                    <td class="mono">{Object.entries(sample.labels).map(([key, value]) => `${key}=${value}`).join(', ')}</td>
                    <td>{sample.value}</td>
                  </tr>
                {/each}
              {/each}
            </tbody>
          </table>
        </div>
      {/if}
    {/if}
  {/if}
</section>

<style>
  .toolbar {
    align-items: center;
  }

  .spacer {
    flex: 1;
  }

  .off {
    display: grid;
    gap: 0.7rem;
  }

  p {
    margin: 0;
  }

  pre {
    max-height: 24rem;
    overflow: auto;
  }

  .cards {
    display: grid;
    grid-template-columns: repeat(auto-fill, minmax(170px, 1fr));
    gap: 0.7rem;
  }

  .metric {
    display: grid;
    align-content: start;
    gap: 0.25rem;
    padding: 0.8rem;
  }

  .metric strong {
    font-size: 1.35rem;
  }

  .detail {
    font-size: 0.75rem;
  }

  .bad {
    color: var(--mb-danger);
  }

  .sort {
    border: 0;
    background: none;
    color: inherit;
    font: inherit;
    padding: 0;
    cursor: pointer;
  }

  .statuses {
    display: flex;
    flex-wrap: wrap;
    gap: 0.25rem;
  }
</style>
