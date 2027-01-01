<script lang="ts">
  import { onMount } from 'svelte'
  import { apiGet, errorMessage } from '../lib/api'
  import CopyButton from '../lib/CopyButton.svelte'
  import Drawer from '../lib/Drawer.svelte'
  import IconBtn from '../lib/IconBtn.svelte'
  import Pager from '../lib/Pager.svelte'
  import type { ListPage } from '../lib/types'

  type LogItem = {
    id: string
    timestamp?: string
    level: string
    origin?: string
    message: string
    details?: string
    data?: unknown
    created_at?: number | string
  }

  const LEVELS = ['trace', 'debug', 'info', 'warn', 'critical']

  let page = $state<ListPage<LogItem> | null>(null)
  let error = $state('')
  let loading = $state(true)
  let cursorStack = $state<string[]>([])
  let after = $state('')
  let levelMode = $state<'min_level' | 'level'>('min_level')
  let level = $state('info')
  let search = $state('')
  let startDate = $state('')
  let endDate = $state('')
  let adminRequests = $state('')
  let limit = $state(50)
  let applied = $state<Record<string, string>>({ min_level: 'info' })
  let viewing = $state<LogItem | null>(null)
  let requestId = 0

  function formatTime(item: LogItem): string {
    if (item.timestamp) return item.timestamp.replace('T', ' ').replace(/Z$/, ' UTC')
    if (typeof item.created_at === 'number') {
      return new Date(item.created_at * 1000).toISOString().replace('T', ' ').replace('.000Z', ' UTC')
    }
    return String(item.created_at ?? '—')
  }

  function toUtcIso(local: string): string {
    const date = new Date(local)
    return Number.isNaN(date.getTime()) ? '' : date.toISOString()
  }

  function hasData(item: LogItem): boolean {
    const data = item.data
    if (data === null || data === undefined || data === '') return false
    if (typeof data === 'object') return Object.keys(data).length > 0
    return true
  }

  function dataText(item: LogItem): string {
    return typeof item.data === 'string' ? item.data : JSON.stringify(item.data ?? {}, null, 2)
  }

  function tone(value: string): string {
    return value === 'critical' || value === 'warn' ? 'bad' : ''
  }

  async function loadPage(nextAfter = after) {
    const id = ++requestId
    loading = true
    error = ''
    try {
      const params = new URLSearchParams({ limit: String(limit), ...applied })
      if (nextAfter) params.set('after', nextAfter)
      const next = await apiGet<ListPage<LogItem>>(`/api/v1/sys/logs?${params}`)
      if (id !== requestId) return
      page = next
      after = nextAfter
    } catch (err) {
      if (id !== requestId) return
      error = errorMessage(err, 'Could not load logs.')
      page = null
    } finally {
      if (id === requestId) loading = false
    }
  }

  onMount(() => {
    void loadPage('')
  })

  function resetPage() {
    cursorStack = []
    void loadPage('')
  }

  function applyFilters(event: Event) {
    event.preventDefault()
    const filters: Record<string, string> = { [levelMode]: level }
    if (search.trim()) filters.search = search.trim()
    if (startDate) filters.start_date = toUtcIso(startDate)
    if (endDate) filters.end_date = toUtcIso(endDate)
    if (adminRequests === 'hide' || adminRequests === 'only') filters.admin = adminRequests
    if (filters.start_date && filters.end_date && filters.start_date > filters.end_date) {
      error = 'The start time must be before the end time.'
      return
    }
    applied = filters
    resetPage()
  }

  function nextPage() {
    if (!page?.has_more || !page.cursor) return
    cursorStack = [...cursorStack, after]
    void loadPage(page.cursor)
  }

  function prevPage() {
    const previous = cursorStack.at(-1)
    if (previous === undefined) return
    cursorStack = cursorStack.slice(0, -1)
    void loadPage(previous)
  }
</script>

<section class="sys-page">
  <form class="card pad toolbar filters" onsubmit={applyFilters}>
    <label class="stack-label">
      Match
      <select bind:value={levelMode}>
        <option value="min_level">At least</option>
        <option value="level">Exactly</option>
      </select>
    </label>
    <label class="stack-label">
      Level
      <select bind:value={level}>
        {#each LEVELS as value (value)}
          <option {value}>{value}</option>
        {/each}
      </select>
    </label>
    <label class="stack-label grow">
      Search
      <input type="search" bind:value={search} placeholder="message or details" />
    </label>
    <label class="stack-label">
      Admin requests
      <select bind:value={adminRequests}>
        <option value="">Show all</option>
        <option value="hide">Hide admin requests</option>
        <option value="only">Admin requests only</option>
      </select>
    </label>
    <label class="stack-label">
      Start (local time)
      <input type="datetime-local" step="1" bind:value={startDate} />
    </label>
    <label class="stack-label">
      End (local time)
      <input type="datetime-local" step="1" bind:value={endDate} />
    </label>
    <button class="primary" type="submit">Apply</button>
  </form>

  {#if error}
    <p class="notice bad">{error}</p>
  {/if}
  {#if loading && !page}
    <p class="muted">Loading logs…</p>
  {:else if page}
    <div class="table-card">
      <table>
        <thead>
          <tr>
            <th>Time</th>
            <th>Level</th>
            <th>Origin</th>
            <th>Message</th>
            <th class="row-actions">Actions</th>
          </tr>
        </thead>
        <tbody>
          {#each page.items as item (item.id)}
            <tr>
              <td class="time">{formatTime(item)}</td>
              <td><span class={['badge', tone(item.level)]}>{item.level}</span></td>
              <td>{item.origin || '—'}</td>
              <td class="wrap">{item.message}{item.details ? ` — ${item.details}` : ''}</td>
              <td class="row-actions">
                <IconBtn icon="view" label="View log" tone="view" onclick={() => (viewing = item)} />
              </td>
            </tr>
          {:else}
            <tr><td colspan="5">No logs.</td></tr>
          {/each}
        </tbody>
      </table>
    </div>
    <Pager
      page={cursorStack.length + 1}
      count={page.items_count}
      hasNext={page.has_more}
      onPrev={prevPage}
      onNext={nextPage}
      bind:limit
      sizes={[25, 50, 100, 250, 500, 1000]}
      max={1000}
      onLimit={resetPage}
    />
  {/if}

  <Drawer title="Log entry" open={Boolean(viewing)} wide onClose={() => (viewing = null)}>
    {#if viewing}
      <div class="form-grid">
        <dl class="facts">
          <div><dt>Time</dt><dd>{formatTime(viewing)}</dd></div>
          <div><dt>Level</dt><dd><span class={['badge', tone(viewing.level)]}>{viewing.level}</span></dd></div>
          <div><dt>Origin</dt><dd>{viewing.origin || '—'}</dd></div>
          <div><dt>ID</dt><dd class="mono">{viewing.id}</dd></div>
          <div><dt>Message</dt><dd>{viewing.message}</dd></div>
          {#if viewing.details}<div><dt>Details</dt><dd>{viewing.details}</dd></div>{/if}
        </dl>
        <div class="stack-label">
          <span>Data</span>
          {#if hasData(viewing)}
            <pre class="code-block">{dataText(viewing)}</pre>
          {:else}
            <p class="hint-text">This entry has no extra data.</p>
          {/if}
        </div>
        <div><CopyButton value={JSON.stringify(viewing, null, 2)} label="Copy entry" /></div>
      </div>
    {/if}
  </Drawer>
</section>

<style>
  .filters {
    align-items: flex-end;
  }

  .time {
    white-space: nowrap;
  }

  .facts {
    margin: 0;
    display: grid;
    gap: 0.6rem;
  }

  dt {
    color: var(--mb-muted);
    font-size: 0.8rem;
  }

  dd {
    margin: 0;
    word-break: break-word;
    white-space: pre-wrap;
  }
</style>
