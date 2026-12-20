<script lang="ts">
  import { apiGet, apiPost, ApiError } from '../lib/api'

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

  async function loadJobs() {
    jobs = await apiGet<BackupJob[]>('/api/v1/sys/backups')
  }

  async function loadUpdate() {
    update = await apiGet<UpdateCheck>('/api/v1/sys/update')
  }

  $effect(() => {
    void Promise.all([loadJobs(), loadUpdate()]).catch((err) => {
      error = err instanceof ApiError ? err.message : 'Could not load backups or updates.'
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

  <form class="card pad form-grid" onsubmit={createBackup}>
    <h3>Backups</h3>
    <p class="muted">SQLite snapshots are written under the data directory. Restore is offline.</p>
    <label class="check"><input type="checkbox" bind:checked={includeFiles} /> include uploaded files</label>
    <label class="check"><input type="checkbox" bind:checked={includeLogs} /> include logs</label>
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

  <div class="card pad form-grid">
    <h3>Updates</h3>
    {#if update}
      <p>Running {update.current_version}. Latest {update.latest_tag || 'unknown'}.</p>
      <p class="muted">{update.update_available ? 'An update is available.' : 'This binary is current, or GitHub could not be reached.'}</p>
      {#if update.release_notes}
        <pre>{update.release_notes}</pre>
      {/if}
      <button class="primary" type="button" disabled={applying || !update.update_available} onclick={applyUpdate}>
        {applying ? 'Applying…' : 'Apply update'}
      </button>
    {:else}
      <p class="muted">Checking for updates…</p>
    {/if}
  </div>
</section>
