<script lang="ts">
  import { onMount } from 'svelte'
  import { apiDelete, apiGet, apiPost, errorMessage } from '../lib/api'
  import { authState } from '../lib/auth.svelte'
  import { confirmAction } from '../lib/confirm.svelte'
  import CopyButton from '../lib/CopyButton.svelte'
  import Drawer from '../lib/Drawer.svelte'
  import FileRulesDrawer from '../lib/FileRulesDrawer.svelte'
  import { contentTypeOf, globalMaxFileSize, isImageType, isInlineSafe, type FileRules } from '../lib/files'
  import IconBtn from '../lib/IconBtn.svelte'
  import { formatBytes } from '../lib/records'
  import { followLink, hrefFor, recordPath } from '../lib/router'
  import { describeRule } from '../lib/rules'
  import type { AccessRule } from '../lib/types'

  type CustomFile = {
    id: string
    filename: string
    original_name: string
    size: number
    content_type: string
    owner_entity: string
    owner_id: string
    get_rule: string | null
    update_rule: string | null
    delete_rule: string | null
    created: string
    updated: string
  }

  // File rules on this page read the catalog entry as @record.
  const recordFields = [
    { name: 'id', type: 'string' },
    { name: 'filename', type: 'string' },
    { name: 'original_name', type: 'string' },
    { name: 'size', type: 'int' },
    { name: 'content_type', type: 'string' },
    { name: 'owner_entity', type: 'string' },
    { name: 'owner_id', type: 'string' },
    { name: 'created', type: 'date' },
    { name: 'updated', type: 'date' },
  ]

  let files = $state<CustomFile[]>([])
  let loading = $state(true)
  let error = $state('')
  let notice = $state('')
  let search = $state('')
  let owner = $state('')
  let rulesFor = $state<CustomFile | null>(null)
  let uploading = $state(false)
  let chosen = $state<File[]>([])
  let uploadError = $state('')
  let busy = $state(false)

  const owners = $derived([...new Set(files.map((file) => file.owner_entity || ''))].sort())
  const visible = $derived.by(() => {
    const term = search.trim().toLowerCase()
    return files.filter((file) => {
      if (owner && (file.owner_entity || '(none)') !== owner) return false
      if (!term) return true
      return [file.original_name, file.filename, file.content_type, file.owner_entity, file.owner_id]
        .some((value) => String(value ?? '').toLowerCase().includes(term))
    })
  })
  const totalSize = $derived(visible.reduce((sum, file) => sum + Number(file.size || 0), 0))

  function urlFor(file: CustomFile): string {
    return `/api/v1/files/@scripts/${encodeURIComponent(file.filename)}`
  }

  function typeOf(file: CustomFile): string {
    return file.content_type || contentTypeOf(file.filename)
  }

  function parseRule(raw: string | null): AccessRule {
    try {
      return raw ? (JSON.parse(raw) as AccessRule) : { mode: '' }
    } catch {
      return { mode: '' }
    }
  }

  function rulesOf(file: CustomFile): FileRules {
    return { get: parseRule(file.get_rule), update: parseRule(file.update_rule), delete: parseRule(file.delete_rule) }
  }

  function ownerPath(file: CustomFile): string {
    if (!file.owner_entity || !file.owner_id) return ''
    if (file.owner_entity === 'mb_admins') return '/admins'
    return recordPath(file.owner_entity, file.owner_id)
  }

  async function load() {
    loading = true
    error = ''
    try {
      const items = await apiGet<CustomFile[]>('/api/v1/files')
      files = [...items].reverse()
    } catch (err) {
      error = errorMessage(err, 'Could not load files.')
    } finally {
      loading = false
    }
  }

  onMount(() => {
    void load()
  })

  function openUpload() {
    chosen = []
    uploadError = ''
    uploading = true
  }

  async function upload(event: Event) {
    event.preventDefault()
    uploadError = ''
    const limit = globalMaxFileSize()
    const tooBig = chosen.find((file) => limit > 0 && file.size > limit)
    if (tooBig) {
      uploadError = `${tooBig.name} is larger than ${formatBytes(limit)}.`
      return
    }
    busy = true
    let done = 0
    try {
      while (done < chosen.length) {
        const form = new FormData()
        form.append('file', chosen[done])
        await apiPost('/api/v1/files', form)
        done += 1
      }
      uploading = false
      notice = `Uploaded ${done} file${done === 1 ? '' : 's'}.`
    } catch (err) {
      uploadError = errorMessage(err, 'Could not upload the file.')
      chosen = chosen.slice(done)
    } finally {
      busy = false
      if (done > 0) await load()
    }
  }

  async function remove(file: CustomFile) {
    const ok = await confirmAction(`${file.original_name || file.filename} will be permanently deleted.`, {
      title: 'Delete file?',
      confirmLabel: 'Delete',
    })
    if (!ok) return
    error = ''
    notice = ''
    try {
      await apiDelete(urlFor(file))
      notice = 'File deleted.'
      await load()
    } catch (err) {
      error = errorMessage(err, 'Could not delete the file.')
    }
  }

  function rulesSaved(file: CustomFile, rules: FileRules) {
    const target = files.find((item) => item.id === file.id)
    if (!target) return
    target.get_rule = JSON.stringify(rules.get)
    target.update_rule = JSON.stringify(rules.update)
    target.delete_rule = JSON.stringify(rules.delete)
    void load()
  }
</script>

<section class="sys-page">
  <div class="toolbar">
    <input class="search" type="search" placeholder="Filter files" aria-label="Filter files" bind:value={search} />
    <select aria-label="Filter by owner entity" bind:value={owner}>
      <option value="">All owners</option>
      {#each owners as name (name)}
        <option value={name || '(none)'}>{name || '(none)'}</option>
      {/each}
    </select>
    <span class="muted">{visible.length} file{visible.length === 1 ? '' : 's'} · {formatBytes(totalSize)}</span>
    <span class="spacer"></span>
    <IconBtn icon="reload" label="Reload" onclick={load} />
    <button class="primary" type="button" onclick={openUpload}>Upload file</button>
  </div>

  {#if error}<p class="notice bad">{error}</p>{/if}
  {#if notice}<p class="notice">{notice}</p>{/if}

  {#if loading && files.length === 0}
    <p class="muted">Loading files…</p>
  {:else}
    <div class="table-card">
      <table>
        <thead>
          <tr>
            <th>File</th>
            <th>Owner</th>
            <th>Size</th>
            <th>Type</th>
            <th>Access</th>
            <th>Created</th>
            <th>Updated</th>
            <th class="row-actions">Actions</th>
          </tr>
        </thead>
        <tbody>
          {#each visible as file (file.id)}
            {@render row(file, urlFor(file), typeOf(file), ownerPath(file))}
          {:else}
            <tr><td colspan="8">{files.length ? 'No files match this filter.' : 'No custom files yet.'}</td></tr>
          {/each}
        </tbody>
      </table>
    </div>
  {/if}

  <Drawer title="Upload file" open={uploading} onClose={() => (uploading = false)}>
    <form class="form-grid" onsubmit={upload}>
      <label class="stack-label">
        Files
        <input type="file" multiple onchange={(event) => (chosen = Array.from(event.currentTarget.files ?? []))} />
      </label>
      <p class="hint-text">Up to {formatBytes(globalMaxFileSize())} per file. New files are owned by you and admin only.</p>
      {#if chosen.length > 0}
        <ul class="hint-text">
          {#each chosen as file, index (index)}
            <li>{file.name} · {formatBytes(file.size)}</li>
          {/each}
        </ul>
      {/if}
      {#if uploadError}<p class="notice bad">{uploadError}</p>{/if}
      <div class="dialog-actions">
        <button class="ghost" type="button" onclick={() => (uploading = false)}>Cancel</button>
        <button class="primary" type="submit" disabled={busy || chosen.length === 0}>{busy ? 'Uploading…' : 'Upload'}</button>
      </div>
    </form>
  </Drawer>

  {#if rulesFor}
    {@render rulesDrawer(rulesFor)}
  {/if}
</section>

{#snippet rulesDrawer(file: CustomFile)}
  <FileRulesDrawer
    path={urlFor(file)}
    file={file.original_name || file.filename}
    known={rulesOf(file)}
    fields={recordFields}
    onClose={() => (rulesFor = null)}
    onSaved={(rules) => rulesSaved(file, rules)}
  />
{/snippet}

{#snippet row(file: CustomFile, url: string, type: string, ownerLink: string)}
  <tr>
    <td>
      <span class="file-cell">
        {#if isImageType(type)}
          <img src={url} alt="" loading="lazy" />
        {/if}
        {#if isInlineSafe(type)}
          <a class="link" href={url} target="_blank" rel="noreferrer" title={file.filename}>{file.original_name || file.filename}</a>
        {:else}
          <a class="link" href={url} download={file.original_name || file.filename} title={`Download ${file.filename}`}>
            {file.original_name || file.filename}
          </a>
        {/if}
      </span>
    </td>
    <td>
      <span class="owner">
        <span>{file.owner_entity || '—'}</span>
        {#if ownerLink}
          <a class="link mono" href={hrefFor(ownerLink)} onclick={(event) => followLink(event, ownerLink)}>
            {file.owner_id === authState.user?.id ? 'you' : file.owner_id}
          </a>
        {:else}
          <span class="mono">{file.owner_id}</span>
        {/if}
      </span>
    </td>
    <td>{formatBytes(Number(file.size))}</td>
    <td>{type}</td>
    <td>{describeRule(parseRule(file.get_rule))}</td>
    <td>{file.created}</td>
    <td>{file.updated}</td>
    <td class="row-actions">
      <CopyButton value={url} label="Copy URL" />
      <IconBtn icon="settings" label="Access rules" tone="accent" onclick={() => (rulesFor = file)} />
      <IconBtn icon="delete" label="Delete" tone="delete" onclick={() => remove(file)} />
    </td>
  </tr>
{/snippet}

<style>
  .spacer {
    flex: 1;
  }

  .file-cell {
    display: flex;
    align-items: center;
    gap: 0.5rem;
  }

  img {
    width: 32px;
    height: 32px;
    object-fit: cover;
    border-radius: 4px;
  }

  .owner {
    display: grid;
    font-size: 0.85rem;
  }

  ul {
    margin: 0;
    padding-left: 1.1rem;
  }
</style>
