<script lang="ts">
  import { untrack } from 'svelte'
  import { apiGet, apiRequest, errorMessage } from './api'
  import { confirmAction } from './confirm.svelte'
  import CopyButton from './CopyButton.svelte'
  import Drawer from './Drawer.svelte'
  import FilePreview from './FilePreview.svelte'
  import FileRulesDrawer from './FileRulesDrawer.svelte'
  import { fileUrl } from './files'
  import { entityPath, formatValue, type RecordRow } from './records'
  import RelationLink from './RelationLink.svelte'
  import type { EntitySchema, SchemaField } from './types'

  let {
    schema,
    id,
    fallback = null,
    refreshTick = 0,
    onClose,
    onEdit,
  }: {
    schema: EntitySchema
    id: string
    fallback?: RecordRow | null
    refreshTick?: number
    onClose: () => void
    onEdit?: (id: string) => void
  } = $props()

  let record = $state<RecordRow | null>(null)
  let error = $state('')
  let revealed = $state(false)
  let actionError = $state('')
  let actionNote = $state('')
  let sending = $state(false)
  let rulesFor = $state('')
  let requestId = 0

  const isView = $derived(schema.type === 'view')
  const fields = $derived(schema.fields ?? [])
  const fieldMap = $derived(new Map(fields.map((field) => [field.name, field])))
  const relations = $derived(fields.filter((field) => field.foreign_key && !field.hidden).map((field) => field.name))
  const secrets = $derived(fields.filter((field) => field.type === 'secret' && !field.hidden))
  const hasSecrets = $derived(Boolean(record) && secrets.some((field) => Boolean(record?.[field.name])))
  const email = $derived(typeof record?.email === 'string' ? record.email : '')
  const verified = $derived(record?.email_verified === true || record?.email_verified === 1)
  const entries = $derived.by(() => {
    if (!record) return []
    const known = fields.filter((field) => field.name in record!).map((field) => field.name)
    const extra = Object.keys(record).filter((key) => !fieldMap.has(key))
    return [...known, ...extra].map((key) => ({ key, value: record![key], field: fieldMap.get(key) }))
  })

  async function load(decrypt = revealed) {
    const current = ++requestId
    error = ''
    if (isView && fallback) {
      record = fallback
      return
    }
    const params = new URLSearchParams()
    if (relations.length > 0) params.set('expand', relations.join(','))
    if (decrypt) params.set('decrypt_secrets', '1')
    const query = params.size > 0 ? `?${params}` : ''
    try {
      const next = await apiGet<RecordRow>(`${entityPath(schema.name, id)}${query}`)
      if (current !== requestId) return
      record = next
      revealed = decrypt
    } catch (err) {
      if (current !== requestId) return
      if (isView && fallback) record = fallback
      else error = errorMessage(err, 'Could not load record.')
    }
  }

  $effect(() => {
    id
    schema.name
    untrack(() => {
      record = null
      revealed = false
      rulesFor = ''
      actionError = ''
      actionNote = ''
      void load(false)
    })
  })

  let handledRefresh = untrack(() => refreshTick)
  $effect(() => {
    if (refreshTick === handledRefresh) return
    handledRefresh = refreshTick
    untrack(() => void load())
  })

  async function sendMail(kind: 'verify-email' | 'password-reset') {
    const label = kind === 'verify-email' ? 'verification email' : 'password reset email'
    const ok = await confirmAction(`Send a ${label} to ${email}?`, {
      title: `Send ${label}`,
      confirmLabel: 'Send',
      danger: false,
    })
    if (!ok) return
    sending = true
    actionError = ''
    actionNote = ''
    try {
      await apiRequest(`/api/v1/auth/${encodeURIComponent(schema.name)}/${kind}/request`, {
        method: 'POST',
        body: { email },
        quietAuth: true,
      })
      actionNote = `The ${label} was sent to ${email}.`
    } catch (err) {
      actionError = errorMessage(err, `Could not send the ${label}.`)
    } finally {
      sending = false
    }
  }

  function isJson(field: SchemaField | undefined, value: unknown): boolean {
    return !field?.foreign_key && value !== null && typeof value === 'object'
  }
</script>

<Drawer title={`View ${schema.name} record`} open onClose={onClose}>
  <div class="detail">
    {#if error}
      <p class="notice bad">{error}</p>
    {:else if !record}
      <p class="muted">Loading record…</p>
    {:else}
      <div class="toolbar">
        {#if onEdit && !isView}
          <button class="ghost" type="button" onclick={() => onEdit(id)}>Edit</button>
        {/if}
        <CopyButton value={JSON.stringify(record, null, 2)} label="Copy JSON" />
        {#if hasSecrets}
          <button class="ghost" type="button" onclick={() => load(!revealed)}>
            {revealed ? 'Hide secrets' : 'Reveal secrets'}
          </button>
        {/if}
      </div>

      <dl class="record-view">
        {#each entries as entry (entry.key)}
          <div>
            <dt>{entry.key}</dt>
            <dd>
              {#if entry.field?.foreign_key}
                <RelationLink relation={entry.field.foreign_key} value={entry.value} />
                {#if entry.value && typeof entry.value === 'object'}
                  <details>
                    <summary>Related {entry.field.foreign_key.entity} record</summary>
                    <pre class="code-block">{JSON.stringify(entry.value, null, 2)}</pre>
                  </details>
                {/if}
              {:else if entry.field?.type === 'file'}
                <FilePreview entity={schema.name} value={entry.value} onRules={(file) => (rulesFor = file)} />
              {:else if isJson(entry.field, entry.value)}
                <pre class="code-block">{JSON.stringify(entry.value, null, 2)}</pre>
              {:else}
                {formatValue(entry.value)}
              {/if}
            </dd>
          </div>
        {/each}
      </dl>

      {#if schema.type === 'auth'}
        <section class="card pad form-grid">
          <h3>Account actions</h3>
          <div class="toolbar">
            <button class="ghost" type="button" disabled={!email || verified || sending} onclick={() => sendMail('verify-email')}>
              Send verification email
            </button>
            <button class="ghost" type="button" disabled={!email || sending} onclick={() => sendMail('password-reset')}>
              Send password reset
            </button>
          </div>
          {#if verified}
            <p class="hint-text">This email address is already verified.</p>
          {/if}
          {#if actionError}<p class="notice bad">{actionError}</p>{/if}
          {#if actionNote}<p class="notice">{actionNote}</p>{/if}
        </section>
      {/if}
    {/if}
  </div>
</Drawer>

{#if rulesFor}
  <FileRulesDrawer
    path={fileUrl(schema.name, rulesFor)}
    file={rulesFor}
    defaults={{ get: schema.rules?.get, update: schema.rules?.update, delete: schema.rules?.delete }}
    {fields}
    onClose={() => (rulesFor = '')}
  />
{/if}

<style>
  .detail {
    display: grid;
    gap: 1rem;
  }

  .record-view {
    display: grid;
    gap: 0.75rem;
    margin: 0;
  }

  .record-view div {
    display: grid;
    gap: 0.15rem;
    min-width: 0;
  }

  .record-view dt {
    color: var(--mb-muted);
    font-size: 0.8rem;
  }

  .record-view dd {
    margin: 0;
    word-break: break-word;
  }

  summary {
    color: var(--mb-muted);
    font-size: 0.8rem;
    cursor: pointer;
  }

  h3 {
    margin: 0;
    font-size: 0.95rem;
  }
</style>
