<script lang="ts">
  import { untrack } from 'svelte'
  import { apiGet, apiPost, ApiError, errorMessage } from '../lib/api'
  import { confirmAction } from '../lib/confirm.svelte'
  import CopyButton from '../lib/CopyButton.svelte'
  import { renderMarkdown } from '../lib/markdown'
  import { formatBytes } from '../lib/records'

  type BackupJob = {
    id: string
    path: string
    state: string
    error: string
    bytes: number
    include_files: boolean
    include_logs: boolean
    background?: boolean
    created_at: string
  }

  type UpdateCheck = {
    current_version: string
    latest_version?: string
    latest_tag: string
    update_available: boolean
    prerelease?: boolean
    platform?: string
    asset_name?: string
    download_url?: string
    release_url?: string
    release_notes?: string
  }

  let { section = 'backups' }: { section?: string } = $props()

  let jobs = $state<BackupJob[]>([])
  let update = $state<UpdateCheck | null>(null)
  let error = $state('')
  let notice = $state('')
  let includeFiles = $state(true)
  let includeLogs = $state(false)
  let background = $state(true)
  let creating = $state(false)
  let applying = $state(false)
  let checking = $state(false)
  let pre = $state(false)
  let force = $state(false)
  let updateRequest = 0

  const running = $derived(jobs.some((job) => job.state === 'running'))
  const sortedJobs = $derived([...jobs].sort((a, b) => String(b.created_at).localeCompare(String(a.created_at))))

  function failedJob(err: unknown): BackupJob | null {
    if (err instanceof ApiError && err.status === 500 && err.data && typeof err.data === 'object') {
      const job = err.data as Partial<BackupJob>
      if (job.id && job.state) return job as BackupJob
    }
    return null
  }

  async function loadJobs() {
    jobs = await apiGet<BackupJob[]>('/api/v1/sys/backups')
  }

  async function fetchJob(id: string): Promise<BackupJob> {
    try {
      return await apiGet<BackupJob>(`/api/v1/sys/backups/${encodeURIComponent(id)}`)
    } catch (err) {
      const job = failedJob(err)
      if (job) return job
      throw err
    }
  }

  function report(job: BackupJob) {
    if (job.state === 'completed') notice = `Backup saved to ${job.path}`
    else if (job.state === 'failed') {
      notice = ''
      error = job.error || 'Backup failed.'
    }
  }

  async function loadUpdate() {
    const id = ++updateRequest
    checking = true
    error = ''
    try {
      const next = await apiGet<UpdateCheck>(`/api/v1/sys/update${pre ? '?pre=1' : ''}`)
      if (id === updateRequest) update = next
    } catch (err) {
      if (id === updateRequest) error = errorMessage(err, 'Could not check for updates.')
    } finally {
      if (id === updateRequest) checking = false
    }
  }

  $effect(() => {
    const current = section
    untrack(() => {
      error = ''
      notice = ''
      if (current === 'updates') void loadUpdate()
      else void loadJobs().catch((err) => (error = errorMessage(err, 'Could not load backups.')))
    })
  })

  $effect(() => {
    if (section !== 'backups' || !running) return
    let stopped = false
    let timer: ReturnType<typeof setTimeout>
    const tick = async () => {
      try {
        const active = untrack(() => jobs.filter((job) => job.state === 'running').map((job) => job.id))
        const results = await Promise.all(active.map(fetchJob))
        if (stopped) return
        jobs = jobs.map((job) => results.find((next) => next.id === job.id) ?? job)
        for (const job of results) report(job)
      } catch (err) {
        if (stopped) return
        error = errorMessage(err, 'Could not check backup progress.')
      }
      if (!stopped) timer = setTimeout(tick, 1000)
    }
    timer = setTimeout(tick, 1000)
    return () => {
      stopped = true
      clearTimeout(timer)
    }
  })

  async function createBackup(event: Event) {
    event.preventDefault()
    creating = true
    error = ''
    notice = ''
    try {
      const body: Record<string, boolean> = { include_files: includeFiles, include_logs: includeLogs }
      // Omitting background lets the server move oversized backups to the background.
      if (background) body.background = true
      const job = await apiPost<BackupJob>('/api/v1/sys/backups', body)
      if (job.state === 'running') notice = 'Backup started in the background.'
      else report(job)
      await loadJobs()
    } catch (err) {
      const job = failedJob(err)
      if (job) {
        report(job)
        await loadJobs().catch(() => {})
      } else {
        error = errorMessage(err, 'Could not create backup.')
      }
    } finally {
      creating = false
    }
  }

  async function applyUpdate() {
    if (!update) return
    const ok = await confirmAction(
      `Replace the server binary with ${update.latest_tag || 'the latest release'}? You will need to restart the server afterwards.`,
      { title: force && !update.update_available ? 'Reinstall release?' : 'Apply update?', confirmLabel: 'Apply' },
    )
    if (!ok) return
    applying = true
    error = ''
    notice = ''
    try {
      const result = await apiPost<UpdateCheck & { applied?: boolean; restart_required?: boolean; path?: string }>(
        '/api/v1/sys/update',
        { pre, force },
      )
      notice = result.restart_required
        ? `Update applied${result.path ? ` to ${result.path}` : ''}. Restart the server to run the new binary.`
        : 'No update applied.'
      force = false
    } catch (err) {
      error = errorMessage(err, 'Could not apply update.')
    } finally {
      applying = false
    }
  }

  function contents(job: BackupJob): string {
    return ['Database', job.include_files && 'Files', job.include_logs && 'Logs'].filter(Boolean).join(', ')
  }

  function safeUrl(url: string | undefined): string {
    return url && /^https?:\/\//i.test(url) ? url : ''
  }
</script>

<section class="sys-page">
  {#if error}
    <p class="notice bad">{error}</p>
  {/if}
  {#if notice}
    <p class="notice">{notice}</p>
  {/if}

  {#if section === 'updates'}
    <div class="card pad form-grid">
      <div class="toolbar">
        <h3 class="grow">Updates</h3>
        <button class="ghost" type="button" disabled={checking || applying} onclick={loadUpdate}>
          {checking ? 'Checking…' : 'Check again'}
        </button>
      </div>
      <label class="toggle-row">
        <span>Include pre-releases</span>
        <input class="switch" type="checkbox" bind:checked={pre} onchange={loadUpdate} disabled={applying} />
      </label>
      {#if update}
        <dl class="facts">
          <div><dt>Running</dt><dd>{update.current_version}</dd></div>
          <div>
            <dt>Latest</dt>
            <dd>
              {#if safeUrl(update.release_url)}
                <a class="link" href={safeUrl(update.release_url)} target="_blank" rel="noreferrer">{update.latest_tag || 'unknown'}</a>
              {:else}
                {update.latest_tag || 'unknown'}
              {/if}
              {#if update.prerelease}<span class="badge">pre-release</span>{/if}
            </dd>
          </div>
          {#if update.platform}<div><dt>Platform</dt><dd>{update.platform}</dd></div>{/if}
          {#if update.asset_name || update.download_url}
            <div>
              <dt>Asset</dt>
              <dd>
                {#if safeUrl(update.download_url)}
                  <a class="link" href={safeUrl(update.download_url)} target="_blank" rel="noreferrer">{update.asset_name || 'Download'}</a>
                {:else}
                  {update.asset_name}
                {/if}
              </dd>
            </div>
          {/if}
        </dl>
        <p class="muted">{update.update_available ? 'An update is available.' : 'This binary is current, or GitHub could not be reached.'}</p>
        {#if update.release_notes}
          <div class="markdown">{@html renderMarkdown(update.release_notes)}</div>
        {:else}
          <p class="muted">No changelog was published for this release.</p>
        {/if}
        <label class="toggle-row">
          <span>Force reinstall even when up to date</span>
          <input class="switch" type="checkbox" bind:checked={force} disabled={applying} />
        </label>
        <div class="dialog-actions">
          <button
            class="primary"
            type="button"
            disabled={applying || checking || (!update.update_available && !(force && update.latest_tag))}
            onclick={applyUpdate}
          >
            {applying ? 'Applying…' : 'Apply update'}
          </button>
        </div>
      {:else if checking}
        <p class="muted">Checking for updates…</p>
      {/if}
    </div>
  {:else}
    <form class="card pad form-grid" onsubmit={createBackup}>
      <h3>Backups</h3>
      <p class="muted">SQLite snapshots are written under the data directory. Restore is offline.</p>
      <label class="toggle-row">
        <span>Include uploaded files</span>
        <input class="switch" type="checkbox" bind:checked={includeFiles} />
      </label>
      <label class="toggle-row">
        <span>Include logs</span>
        <input class="switch" type="checkbox" bind:checked={includeLogs} />
      </label>
      <label class="toggle-row">
        <span>Run in the background</span>
        <input class="switch" type="checkbox" bind:checked={background} />
      </label>
      {#if !background}
        <p class="hint-text">Large backups still run in the background.</p>
      {/if}
      <div class="dialog-actions">
        <button class="primary" type="submit" disabled={creating}>{creating ? 'Creating…' : 'Create backup'}</button>
      </div>
    </form>

    <div class="table-card">
      <table>
        <thead>
          <tr>
            <th>Created</th>
            <th>State</th>
            <th>Contents</th>
            <th>Size</th>
            <th>Path</th>
          </tr>
        </thead>
        <tbody>
          {#each sortedJobs as job (job.id)}
            <tr>
              <td title={job.id}>{job.created_at}</td>
              <td class="wrap">
                <span class={['badge', job.state === 'completed' && 'ok', job.state === 'failed' && 'bad']}>{job.state}</span>
                {#if job.error}<div class="error-text job-error">{job.error}</div>{/if}
              </td>
              <td>{contents(job)}</td>
              <td>{job.bytes ? formatBytes(job.bytes) : '—'}</td>
              <td class="wrap">
                <span class="mono">{job.path}</span>
                <CopyButton value={job.path} label="Copy path" />
              </td>
            </tr>
          {:else}
            <tr><td colspan="5">No backups in this process.</td></tr>
          {/each}
        </tbody>
      </table>
    </div>
  {/if}
</section>

<style>
  h3 {
    margin: 0;
  }

  .facts {
    margin: 0;
    display: grid;
    gap: 0.3rem;
  }

  .facts div {
    display: grid;
    grid-template-columns: 7rem 1fr;
    gap: 0.6rem;
  }

  dt {
    color: var(--mb-muted);
  }

  dd {
    margin: 0;
    word-break: break-word;
  }

  .job-error {
    margin-top: 0.25rem;
    font-size: 0.8rem;
  }
</style>
