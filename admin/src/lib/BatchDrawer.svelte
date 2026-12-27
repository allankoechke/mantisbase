<script lang="ts">
  import { errorMessage } from './api'
  import { BATCH_SIZE, batchFailures, batchFields, parseImport, runBatch, type BatchResult } from './batch'
  import Drawer from './Drawer.svelte'
  import RecordForm from './RecordForm.svelte'
  import type { EntitySchema } from './types'

  let {
    schema,
    mode,
    ids = [],
    initialResult = null,
    onClose,
    onDone,
  }: {
    schema: EntitySchema
    mode: 'edit' | 'import' | 'result'
    ids?: string[]
    initialResult?: BatchResult | null
    onClose: () => void
    onDone: (result: BatchResult) => void
  } = $props()

  let text = $state('')
  let error = $state('')
  let busy = $state(false)
  let progress = $state(0)
  let total = $state(0)
  let outcome = $state<BatchResult | null>(null)

  const result = $derived(outcome ?? initialResult)
  const failures = $derived(result ? batchFailures(result) : [])
  const preview = $derived.by(() => {
    if (!text.trim()) return null
    try {
      return parseImport(schema, text)
    } catch {
      return null
    }
  })
  const example = $derived(
    JSON.stringify([Object.fromEntries(batchFields(schema).slice(0, 3).map((field) => [field.name, '…']))], null, 2),
  )
  const title = $derived(
    result ? 'Batch results' : mode === 'edit' ? `Edit ${ids.length} ${schema.name} records` : `Import ${schema.name} records`,
  )

  async function run(method: 'POST' | 'PATCH', items: unknown[]) {
    progress = 0
    total = items.length
    const next = await runBatch(schema.name, method, items, (done) => (progress = done))
    outcome = next
    onDone(next)
  }

  async function applyEdit(payload: { json: Record<string, unknown> }) {
    await run('PATCH', ids.map((id) => ({ ...payload.json, id })))
  }

  async function runImport(event: Event) {
    event.preventDefault()
    error = ''
    busy = true
    try {
      const { records } = parseImport(schema, text)
      await run('POST', records)
    } catch (err) {
      error = errorMessage(err, 'Could not import records.')
    } finally {
      busy = false
    }
  }

  async function loadFile(event: Event) {
    const file = (event.currentTarget as HTMLInputElement).files?.[0]
    if (file) text = await file.text()
  }
</script>

<Drawer {title} open onClose={onClose}>
  {#if result}
    <div class="form-grid">
      <p class={['notice', result.failed > 0 && 'bad']}>
        {result.ok} succeeded, {result.failed} failed.
      </p>
      {#if failures.length > 0}
        <ul class="failures">
          {#each failures as item (item.index)}
            <li>
              <span class="mono">{mode === 'import' ? `Record ${item.index + 1}` : (item.id ?? `Item ${item.index + 1}`)}</span>
              <span>{item.status ? `${item.status}: ` : ''}{item.error || 'Failed.'}</span>
            </li>
          {/each}
        </ul>
      {/if}
      <div class="dialog-actions">
        <button class="primary" type="button" onclick={onClose}>Done</button>
      </div>
    </div>
  {:else if mode === 'edit'}
    <p class="hint-text intro">Chosen fields are written to every selected record. File fields cannot be changed in a batch.</p>
    <RecordForm {schema} bulk submitLabel={`Update ${ids.length} records`} onSubmit={applyEdit} onCancel={onClose} />
  {:else}
    <form class="form-grid" onsubmit={runImport}>
      <p class="hint-text">
        Paste a JSON array of records. Imports are sent in chunks of {BATCH_SIZE}. File fields and read-only fields are left out.
      </p>
      <label class="stack-label">
        JSON file
        <input type="file" accept="application/json,.json" onchange={loadFile} />
      </label>
      <label class="stack-label">
        Records
        <textarea class="mono" rows="14" bind:value={text} placeholder={example}></textarea>
      </label>
      {#if preview}
        <p class="hint-text">
          {preview.records.length} record{preview.records.length === 1 ? '' : 's'} ready.
          {#if preview.dropped.length > 0}Skipping {preview.dropped.join(', ')}.{/if}
        </p>
      {/if}
      {#if busy && total > BATCH_SIZE}
        <p class="hint-text">Imported {progress} of {total}…</p>
      {/if}
      {#if error}<p class="notice bad">{error}</p>{/if}
      <div class="dialog-actions">
        <button class="ghost" type="button" onclick={onClose}>Cancel</button>
        <button class="primary" type="submit" disabled={busy || !text.trim()}>{busy ? 'Importing…' : 'Import'}</button>
      </div>
    </form>
  {/if}
</Drawer>

<style>
  .intro {
    margin: 0 0 0.8rem;
  }

  textarea {
    resize: vertical;
  }

  .failures {
    margin: 0;
    padding: 0;
    list-style: none;
    display: grid;
    gap: 0.5rem;
  }

  .failures li {
    display: grid;
    gap: 0.15rem;
    font-size: 0.85rem;
    word-break: break-word;
  }
</style>
