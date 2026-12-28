<script lang="ts">
  import { apiDocs, DOC_LANGS, type DocEndpoint, type DocLang } from './apiDocs'
  import CopyButton from './CopyButton.svelte'
  import { highlightDoc } from './docHighlight'
  import IconBtn from './IconBtn.svelte'
  import type { EntitySchema, SchemaField } from './types'

  let {
    schema,
    viewColumns = [],
    onClose,
  }: {
    schema: EntitySchema
    viewColumns?: SchemaField[]
    onClose: () => void
  } = $props()

  const LANG_KEY = 'mb-admin-docs-lang'
  const origin = window.location.origin

  function storedLang(): DocLang {
    try {
      const value = localStorage.getItem(LANG_KEY)
      return DOC_LANGS.find((item) => item.id === value)?.id ?? 'js'
    } catch {
      return 'js'
    }
  }

  let lang = $state<DocLang>(storedLang())
  let selected = $state('list')
  let responseIndex = $state<Record<string, number>>({})
  let content = $state<HTMLElement | null>(null)

  const sections = $derived(apiDocs(schema, origin, viewColumns))
  const section = $derived(sections.find((item) => item.id === selected) ?? sections[0])
  const language = $derived(DOC_LANGS.find((item) => item.id === lang) ?? DOC_LANGS[0])
  const example = $derived(section.examples[lang])
  const groups = $derived([
    sections.filter((item) => item.group === 'records'),
    sections.filter((item) => item.group === 'auth'),
  ].filter((group) => group.length > 0))

  function pick(id: string) {
    selected = id
    content?.scrollTo({ top: 0 })
  }

  function pickLang(next: DocLang) {
    lang = next
    try {
      localStorage.setItem(LANG_KEY, next)
    } catch {
      // The choice still applies while the drawer is open.
    }
  }

  function endpointKey(endpoint: DocEndpoint): string {
    return `${section.id}:${endpoint.method}:${endpoint.path}`
  }

  function absolute(endpoint: DocEndpoint): string {
    const root = endpoint.method === 'WS' ? origin.replace(/^http/, 'ws') : origin
    return `${root}${endpoint.path}`
  }
</script>

<svelte:window
  onkeydown={(event) => {
    if (event.key === 'Escape') onClose()
  }}
/>

{#snippet rich(text: string)}
  {#each text.split('`') as part, index (index)}{#if index % 2}<code>{part}</code>{:else}{part}{/if}{/each}
{/snippet}

{#snippet codeBlock(code: string, kind: DocLang | 'json')}
  <div class="code">
    <pre><code>{#each highlightDoc(code, kind) as token, index (index)}{#if token.kind}<span class={`mbs-${token.kind}`}>{token.text}</span>{:else}{token.text}{/if}{/each}</code></pre>
  </div>
{/snippet}

<div class="drawer-backdrop" role="presentation" onclick={onClose}>
  <div
    class="drawer docs-drawer"
    role="dialog"
    aria-modal="true"
    aria-label={`${schema.name} API docs`}
    tabindex="-1"
    onclick={(event) => event.stopPropagation()}
    onkeydown={(event) => {
      if (event.key !== 'Escape') event.stopPropagation()
    }}
  >
    <nav class="docs-nav" aria-label="API sections">
      {#each groups as group, index (index)}
        {#if index > 0}<hr />{/if}
        {#each group as item (item.id)}
          <button
            type="button"
            class={['nav-item', item.id === section.id && 'active']}
            aria-current={item.id === section.id ? 'true' : undefined}
            onclick={() => pick(item.id)}
          >
            {item.title}
          </button>
        {/each}
      {/each}
    </nav>

    <div class="docs-main">
      <header class="docs-head">
        <h2>{section.title} ({schema.name})</h2>
        <IconBtn icon="close" label="Close" onclick={onClose} />
      </header>
      <div class="docs-body" bind:this={content}>
        {#if schema.has_api === false}
          <p class="notice">API access is off for this entity, so these routes are unavailable until you enable it in entity settings.</p>
        {/if}
        <p class="lead">{section.description}</p>

        <section class="examples">
          <div class="toolbar">
            <div class="tabs" role="tablist" aria-label="Example language">
              {#each DOC_LANGS as item (item.id)}
                <button type="button" role="tab" class={['tab', lang === item.id && 'active']} aria-selected={lang === item.id} onclick={() => pickLang(item.id)}>
                  {item.label}
                </button>
              {/each}
            </div>
            <CopyButton value={example} ariaLabel="Copy example code" />
          </div>
          {@render codeBlock(example, lang)}
          {#if language.link}
            <div class="sdk-meta">
              <code>{language.install}</code>
              <a class="link" href={language.link} target="_blank" rel="noreferrer">{language.label} docs</a>
            </div>
          {/if}
        </section>

        <h3>API details</h3>
        {#each section.endpoints as endpoint (endpointKey(endpoint))}
          {const key = $derived(endpointKey(endpoint))}
          {const active = $derived(responseIndex[key] ?? 0)}
          {const response = $derived(endpoint.responses[active] ?? endpoint.responses[0])}
          <section class="endpoint">
            <div class="route">
              <span class={['method', endpoint.method.toLowerCase()]}>{endpoint.method}</span>
              <code>{endpoint.path}</code>
              <CopyButton value={absolute(endpoint)} ariaLabel="Copy endpoint URL" />
            </div>
            <p class="access">{@render rich(endpoint.access)}</p>
            {#if endpoint.note}
              <p class="access">{@render rich(endpoint.note)}</p>
            {/if}

            {#each endpoint.tables as group (group.title)}
              <div class="params">
                <table>
                  <thead>
                    <tr><th>{group.title}</th><th>Type</th><th>Description</th></tr>
                  </thead>
                  <tbody>
                    {#each group.params as item (item.name)}
                      <tr>
                        <td class="param-name">
                          {item.name}
                          {#if item.required}<span class="required">required</span>{/if}
                        </td>
                        <td><span class="type">{item.type}</span></td>
                        <td class="param-desc">
                          {@render rich(item.description)}
                          {#if item.example}
                            <pre class="example">{item.example}</pre>
                          {/if}
                        </td>
                      </tr>
                    {/each}
                  </tbody>
                </table>
              </div>
            {/each}

            <div class="responses">
              <div class="toolbar">
                <div class="response-tabs" role="tablist" aria-label="Responses">
                  <span class="muted">Responses</span>
                  {#each endpoint.responses as item, index (item.status)}
                    <button
                      type="button"
                      role="tab"
                      class={['status', index === active && 'active', /^[45]/.test(item.status) && 'bad']}
                      aria-selected={index === active}
                      onclick={() => (responseIndex[key] = index)}
                    >
                      {item.status}
                    </button>
                  {/each}
                </div>
                {#if response.body !== undefined}
                  <CopyButton value={JSON.stringify(response.body, null, 2)} ariaLabel="Copy response" />
                {/if}
              </div>
              {#if response.body !== undefined}
                {@render codeBlock(JSON.stringify(response.body, null, 2), 'json')}
              {:else}
                <p class="empty-response">{response.text}</p>
              {/if}
            </div>
          </section>
        {/each}
      </div>
    </div>
  </div>
</div>

<style>
  .docs-drawer {
    width: min(1040px, 100%);
    flex-direction: row;
  }

  .docs-nav {
    flex: none;
    width: 190px;
    overflow-y: auto;
    padding: 0.9rem 0.6rem;
    border-right: 1px solid var(--mb-border);
    background: var(--mb-bg);
    display: flex;
    flex-direction: column;
    gap: 2px;
  }

  .docs-nav hr {
    width: 100%;
    border: 0;
    border-top: 1px solid var(--mb-border);
    margin: 0.5rem 0;
  }

  .nav-item {
    border: 0;
    border-radius: 7px;
    background: transparent;
    color: var(--mb-muted);
    text-align: left;
    padding: 0.5rem 0.7rem;
    font: inherit;
    font-size: 0.9rem;
    cursor: pointer;
    white-space: nowrap;
  }

  .nav-item:hover {
    color: var(--mb-fg);
    background: color-mix(in srgb, var(--mb-fg) 6%, transparent);
  }

  .nav-item.active {
    color: var(--mb-fg);
    font-weight: 600;
    background: color-mix(in srgb, var(--mb-accent) 18%, transparent);
  }

  .docs-main {
    flex: 1;
    min-width: 0;
    display: flex;
    flex-direction: column;
  }

  .docs-head {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 0.75rem;
    padding: 1rem 1.25rem;
    border-bottom: 1px solid var(--mb-border);
  }

  h2 {
    margin: 0;
    font-size: 1.1rem;
  }

  .docs-body {
    flex: 1;
    min-height: 0;
    overflow: auto;
    padding: 1.1rem 1.25rem 2rem;
    display: flex;
    flex-direction: column;
    gap: 1rem;
  }

  .docs-body > * {
    flex-shrink: 0;
  }

  p {
    margin: 0;
  }

  .lead {
    color: var(--mb-muted);
  }

  .examples {
    display: flex;
    flex-direction: column;
    gap: 0.5rem;
    min-width: 0;
  }

  .tabs {
    align-self: flex-start;
    flex-wrap: wrap;
  }

  .tab {
    font-family: inherit;
    cursor: pointer;
  }

  .code {
    position: relative;
    min-width: 0;
  }

  .code pre {
    margin: 0;
    padding: 0.9rem 1rem;
    max-height: 460px;
    overflow: auto;
    border: 1px solid var(--mb-border);
    border-radius: var(--mb-radius);
    background: var(--mb-bg);
    font-family: var(--mb-mono);
    font-size: 0.8rem;
    line-height: 1.6;
  }

  .toolbar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    flex-wrap: wrap;
    gap: 0.5rem;
  }

  .toolbar :global(.copy-btn),
  .route :global(.copy-btn) {
    min-height: 26px;
    padding: 0.1rem 0.5rem;
    font-size: 0.75rem;
    background: var(--mb-bg-elevated);
  }

  .sdk-meta {
    display: flex;
    justify-content: space-between;
    flex-wrap: wrap;
    gap: 0.5rem;
    font-size: 0.8rem;
    color: var(--mb-muted);
  }

  code {
    font-family: var(--mb-mono);
  }

  .access code,
  .param-desc > code {
    font-size: 0.85em;
    padding: 0.05rem 0.3rem;
    border-radius: 4px;
    background: color-mix(in srgb, var(--mb-fg) 8%, transparent);
    overflow-wrap: anywhere;
  }

  .endpoint {
    display: flex;
    flex-direction: column;
    gap: 0.7rem;
    min-width: 0;
  }

  .endpoint + .endpoint {
    margin-top: 1rem;
    padding-top: 1.25rem;
    border-top: 1px solid var(--mb-border);
  }

  .route {
    display: flex;
    align-items: center;
    gap: 0.65rem;
    padding: 0.55rem 0.65rem;
    border: 1px solid color-mix(in srgb, var(--mbs-field) 35%, var(--mb-border));
    border-radius: var(--mb-radius);
    background: color-mix(in srgb, var(--mbs-field) 10%, var(--mb-bg-elevated));
  }

  .route code {
    flex: 1;
    min-width: 0;
    font-size: 0.85rem;
    overflow-wrap: anywhere;
  }

  .method {
    --tone: var(--mbs-field);
    padding: 0.15rem 0.45rem;
    border-radius: 5px;
    font-family: var(--mb-mono);
    font-size: 0.75rem;
    font-weight: 700;
    color: var(--tone);
    background: color-mix(in srgb, var(--tone) 16%, var(--mb-bg));
  }

  .method.post {
    --tone: var(--mb-ok);
  }

  .method.patch {
    --tone: var(--mbs-warning);
  }

  .method.delete {
    --tone: var(--mb-danger);
  }

  .method.ws {
    --tone: var(--mbs-method);
  }

  .access {
    font-size: 0.88rem;
    color: var(--mb-muted);
  }

  .params {
    overflow-x: auto;
    border: 1px solid var(--mb-border);
    border-radius: var(--mb-radius);
  }

  table {
    width: 100%;
    border-collapse: collapse;
    font-size: 0.88rem;
  }

  th,
  td {
    text-align: left;
    padding: 0.6rem 0.75rem;
    border-bottom: 1px solid var(--mb-border);
  }

  th {
    color: var(--mb-muted);
    font-weight: 600;
    white-space: nowrap;
    background: color-mix(in srgb, var(--mb-bg) 70%, var(--mb-bg-elevated));
  }

  tbody tr:last-child td {
    border-bottom: 0;
  }

  td {
    vertical-align: top;
  }

  .param-name {
    font-family: var(--mb-mono);
    font-size: 0.82rem;
    white-space: nowrap;
  }

  .required {
    display: block;
    font-family: var(--mb-font);
    font-size: 0.72rem;
    color: var(--mb-danger);
  }

  .type {
    display: inline-block;
    padding: 0.05rem 0.4rem;
    border-radius: 5px;
    font-size: 0.78rem;
    white-space: nowrap;
    background: color-mix(in srgb, var(--mb-fg) 9%, transparent);
  }

  .param-desc {
    width: 100%;
    min-width: 220px;
  }

  .example {
    margin: 0.45rem 0 0;
    padding: 0.45rem 0.6rem;
    border-radius: 6px;
    background: var(--mb-bg);
    font-family: var(--mb-mono);
    font-size: 0.78rem;
    white-space: pre-wrap;
    overflow-wrap: anywhere;
  }

  .responses {
    display: flex;
    flex-direction: column;
    gap: 0.45rem;
    min-width: 0;
  }

  .response-tabs {
    display: flex;
    align-items: center;
    flex-wrap: wrap;
    gap: 0.35rem;
    font-size: 0.85rem;
  }

  .response-tabs .muted {
    margin-right: 0.35rem;
  }

  .status {
    --tone: var(--mb-ok);
    border: 1px solid var(--mb-border);
    border-radius: 6px;
    padding: 0.15rem 0.55rem;
    background: transparent;
    color: var(--mb-muted);
    font-family: var(--mb-mono);
    font-size: 0.78rem;
    cursor: pointer;
  }

  .status.bad {
    --tone: var(--mb-danger);
  }

  .status.active {
    color: var(--tone);
    border-color: color-mix(in srgb, var(--tone) 50%, var(--mb-border));
    background: color-mix(in srgb, var(--tone) 12%, transparent);
  }

  .empty-response {
    padding: 0.7rem 1rem;
    border: 1px solid var(--mb-border);
    border-radius: var(--mb-radius);
    background: var(--mb-bg);
    color: var(--mb-muted);
    font-size: 0.88rem;
  }

  @media (max-width: 760px) {
    .docs-drawer {
      flex-direction: column;
    }

    .docs-nav {
      width: 100%;
      flex-direction: row;
      overflow-x: auto;
      padding: 0.5rem;
      border-right: 0;
      border-bottom: 1px solid var(--mb-border);
    }

    .docs-nav hr {
      display: none;
    }

    .docs-main {
      min-height: 0;
    }

    .docs-body {
      padding: 1rem 0.9rem 2rem;
    }

    table,
    thead,
    tbody,
    thead tr,
    th:first-child {
      display: block;
    }

    th:not(:first-child) {
      display: none;
    }

    tbody tr {
      display: flex;
      flex-wrap: wrap;
      align-items: baseline;
      gap: 0.4rem 0.6rem;
      padding: 0.65rem 0.75rem;
      border-bottom: 1px solid var(--mb-border);
    }

    tbody tr:last-child {
      border-bottom: 0;
    }

    td {
      padding: 0;
      border: 0;
    }

    .required {
      display: inline;
      margin-left: 0.3rem;
    }

    .param-desc {
      min-width: 0;
    }
  }
</style>
