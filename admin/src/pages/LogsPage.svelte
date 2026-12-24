<script lang="ts">
  import { apiGet, ApiError } from '../lib/api'
  import type { ListPage } from '../lib/types'

  type LogItem = {
    id: string
    timestamp?: string
    level: string
    origin?: string
    message: string
    details?: string
    created_at?: number | string
  }

  let page = $state<ListPage<LogItem> | null>(null)
  let error = $state('')
  let loading = $state(true)
  let cursorStack = $state<string[]>([])
  let after = $state('')
  let minLevel = $state('info')
  let level = $state('')
  let search = $state('')
  let startDate = $state('')
  let endDate = $state('')

  function formatTime(item: LogItem): string {
    if (typeof item.created_at === 'number') {
      return new Date(item.created_at * 1000).toISOString().replace('T', ' ').replace('.000Z', ' UTC')
    }
    return item.timestamp || String(item.created_at ?? '—')
  }

  async function loadPage(nextAfter = after) {
    loading = true
    error = ''
    try {
      const params = new URLSearchParams({ limit: '50', min_level: minLevel })
      if (nextAfter) params.set('after', nextAfter)
      if (level) params.set('level', level)
      if (search.trim()) params.set('search', search.trim())
      if (startDate) params.set('start_date', startDate)
      if (endDate) params.set('end_date', endDate)
      page = await apiGet<ListPage<LogItem>>(`/api/v1/sys/logs?${params}`)
      after = nextAfter
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not load logs.'
      page = null
    } finally {
      loading = false
    }
  }

  $effect(() => {
    void loadPage('')
  })

  function applyFilters(event: Event) {
    event.preventDefault()
    cursorStack = []
    void loadPage('')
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
  <form class="card pad toolbar" onsubmit={applyFilters}>
    <label class="stack-label">
      Min level
      <select bind:value={minLevel}>
        <option value="trace">trace</option>
        <option value="debug">debug</option>
        <option value="info">info</option>
        <option value="warn">warn</option>
        <option value="critical">critical</option>
      </select>
    </label>
    <label class="stack-label">
      Exact level
      <select bind:value={level}>
        <option value="">any</option>
        <option value="trace">trace</option>
        <option value="debug">debug</option>
        <option value="info">info</option>
        <option value="warn">warn</option>
        <option value="critical">critical</option>
      </select>
    </label>
    <label class="stack-label grow">
      Search
      <input type="search" bind:value={search} placeholder="message or details" />
    </label>
    <label class="stack-label">
      Start
      <input type="datetime-local" bind:value={startDate} />
    </label>
    <label class="stack-label">
      End
      <input type="datetime-local" bind:value={endDate} />
    </label>
    <button class="primary" type="submit">Apply</button>
  </form>

  {#if error}
    <p class="error-text">{error}</p>
  {:else if loading && !page}
    <p class="muted">Loading logs…</p>
  {:else}
    <div class="table-card">
      <table>
        <thead>
          <tr>
            <th>Time</th>
            <th>Level</th>
            <th>Origin</th>
            <th>Message</th>
          </tr>
        </thead>
        <tbody>
          {#if !page || page.items.length === 0}
            <tr><td colspan="4">No logs.</td></tr>
          {:else}
            {#each page.items as item (item.id)}
              <tr>
                <td>{formatTime(item)}</td>
                <td><span class="badge">{item.level}</span></td>
                <td>{item.origin || '—'}</td>
                <td class="wrap">{item.message}{item.details ? ` — ${item.details}` : ''}</td>
              </tr>
            {/each}
          {/if}
        </tbody>
      </table>
    </div>
    <div class="pager">
      <button class="ghost" type="button" onclick={prevPage} disabled={cursorStack.length === 0}>Previous</button>
      <span class="muted">{page?.items_count ?? 0} rows</span>
      <button class="ghost" type="button" onclick={nextPage} disabled={!page?.has_more}>Next</button>
    </div>
  {/if}
</section>
