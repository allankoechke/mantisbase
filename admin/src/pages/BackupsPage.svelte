<script lang="ts">
  import { apiGet, apiPost, ApiError } from '../lib/api'
  import { renderMarkdown } from '../lib/markdown'

  type BackupJob = {
    id: string
    path: string
    state: string
    error: string
    bytes: number
    include_files: boolean
    include_logs: boolean
    created_at: string
  }

  type UpdateCheck = {
    current_version: string
    latest_tag: string
    update_available: boolean
    asset_name?: string
    download_url?: string
    release_notes?: string
  }

  let jobs = $state<BackupJob[]>([])
  let update = $state<UpdateCheck | null>(null)
  let error = $state('')
  let notice = $state('')
  let includeFiles = $state(true)
  let includeLogs = $state(false)
  let creating = $state(false)
  let applying = $state(false)

  let { section = 'backups' }: { section?: string } = $props()

  async function loadJobs() {
    jobs = await apiGet<BackupJob[]>('/api/v1/sys/backups')
  }

  async function loadUpdate() {
    update = await apiGet<UpdateCheck>('/api/v1/sys/update')
  }

  $effect(() => {
    const task = section === 'updates' ? loadUpdate() : loadJobs()
    void task.catch((err) => {
      error = err instanceof ApiError ? err.message : section === 'updates' ? 'Could not load updates.' : 'Could not load backups.'
    })
  })

  async function createBackup(event: Event) {
    event.preventDefault()
    creating = true
    error = ''
    notice = ''
    try {
      const job = await apiPost<BackupJob>('/api/v1/sys/backups', {
        include_files: includeFiles,
        include_logs: includeLogs,
      })
      notice = job.state === 'running' ? 'Backup started in the background.' : `Backup ${job.state}.`
      await poll(job.id)
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not create backup.'
    } finally {
      creating = false
    }
  }

  async function poll(id: string) {
    for (let i = 0; i < 20; i += 1) {
      const job = await apiGet<BackupJob>(`/api/v1/sys/backups/${encodeURIComponent(id)}`)
      await loadJobs()
      if (job.state !== 'running') {
        notice = job.state === 'completed' ? `Backup saved to ${job.path}` : job.error || 'Backup failed.'
        return
      }
      await new Promise((resolve) => setTimeout(resolve, 500))
    }
  }

  async function applyUpdate() {
    applying = true
    error = ''
    notice = ''
    try {
      const result = await apiPost<UpdateCheck & { applied?: boolean; restart_required?: boolean }>(
        '/api/v1/sys/update',
        {},
      )
      notice = result.restart_required
        ? 'Update applied. Restart the server to run the new binary.'
        : 'No update applied.'
      await loadUpdate()
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not apply update.'
    } finally {
      applying = false
    }
  }
</script>

<section class="sys-page">
  {#if error}
    <p class="error-text">{error}</p>
  {/if}
  {#if notice}
    <p class="muted">{notice}</p>
  {/if}

  {#if section === 'updates'}
    <div class="card pad form-grid">
      <h3>Updates</h3>
      {#if update}
        <p>Running {update.current_version}. Latest {update.latest_tag || 'unknown'}.</p>
        <p class="muted">{update.update_available ? 'An update is available.' : 'This binary is current, or GitHub could not be reached.'}</p>
        {#if update.release_notes}
          <div class="markdown">{@html renderMarkdown(update.release_notes)}</div>
        {:else}
          <p class="muted">No changelog was published for this release.</p>
        {/if}
        <button class="primary" type="button" disabled={applying || !update.update_available} onclick={applyUpdate}>
          {applying ? 'Applying…' : 'Apply update'}
        </button>
      {:else}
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
      <button class="primary" type="submit" disabled={creating}>{creating ? 'Creating…' : 'Create backup'}</button>
    </form>

    <div class="table-card">
      <table>
        <thead>
          <tr>
            <th>ID</th>
            <th>State</th>
            <th>Bytes</th>
            <th>Path</th>
          </tr>
        </thead>
        <tbody>
          {#if jobs.length === 0}
            <tr><td colspan="4">No backups in this process.</td></tr>
          {:else}
            {#each jobs as job (job.id)}
              <tr>
                <td>{job.id}</td>
                <td>{job.state}</td>
                <td>{job.bytes}</td>
                <td class="wrap">{job.path}</td>
              </tr>
            {/each}
          {/if}
        </tbody>
      </table>
    </div>
  {/if}
</section>
