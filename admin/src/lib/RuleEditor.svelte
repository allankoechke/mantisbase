<script lang="ts">
  import { loadSchemas, schemaState } from './schemas.svelte'
  import type { AccessRule } from './types'

  let {
    name,
    rule = $bindable(),
    extraEntities = [],
    fileRule = false,
  }: {
    name: string
    rule: AccessRule
    extraEntities?: string[]
    fileRule?: boolean
  } = $props()

  $effect(() => {
    void loadSchemas().catch(() => {})
  })

  const tokens = $derived(
    (rule.entity ?? '')
      .split(',')
      .map((item) => item.trim())
      .filter(Boolean),
  )
  const authEntities = $derived([
    ...new Set([
      ...extraEntities,
      ...schemaState.items.filter((item) => item.schema.type === 'auth').map((item) => item.schema.name),
      ...tokens.map((token) => token.replace(/^!/, '')),
    ]),
  ])

  function stateOf(entity: string): 'none' | 'allow' | 'exclude' {
    if (tokens.includes(`!${entity}`)) return 'exclude'
    if (tokens.includes(entity)) return 'allow'
    return 'none'
  }

  function cycle(entity: string) {
    const current = stateOf(entity)
    const rest = tokens.filter((token) => token.replace(/^!/, '') !== entity)
    if (current === 'none') rest.push(entity)
    if (current === 'allow') rest.push(`!${entity}`)
    rule.entity = rest.join(',')
  }
</script>

<div class="rule">
  <div class="rule-head">
    <strong>{name}</strong>
    <select bind:value={rule.mode} aria-label={`${name} rule mode`}>
      <option value="">admin only</option>
      <option value="public">public</option>
      <option value="auth">signed-in users</option>
      <option value="custom">custom expression</option>
    </select>
  </div>
  {#if rule.mode === 'auth'}
    <div class="rule-body">
      {#if authEntities.length > 0}
        <div class="chips">
          {#each authEntities as entity (entity)}
            <button
              type="button"
              class={['chip', stateOf(entity)]}
              title="Click to allow, exclude, or clear"
              onclick={() => cycle(entity)}
            >
              {stateOf(entity) === 'exclude' ? `!${entity}` : entity}
            </button>
          {/each}
        </div>
      {/if}
      <input
        type="text"
        bind:value={rule.entity}
        placeholder="Any auth entity, or users,!guests"
        aria-label={`${name} auth entities`}
      />
      <p class="hint-text">
        Click an entity to allow it, again to exclude it with <code>!</code>. Leave empty to allow every signed-in user.
      </p>
    </div>
  {:else if rule.mode === 'custom'}
    <div class="rule-body">
      <textarea
        class="mono"
        rows="2"
        bind:value={rule.expr}
        placeholder="auth.id && auth.id == req.body.owner"
        aria-label={`${name} expression`}
      ></textarea>
      {#if !rule.expr?.trim()}
        <p class="hint-text error-text">An empty expression denies everyone except admins.</p>
      {/if}
      <details>
        <summary class="hint-text">Expression help</summary>
        <ul class="hint-text">
          <li><code>auth.type</code> is guest, user, or admin. <code>auth.id</code> and <code>auth.entity</code> identify the caller.</li>
          <li><code>auth.user</code> is the caller's record, for example <code>auth.user && auth.user.role == 'editor'</code>.</li>
          <li><code>req.body</code> is the request body, and <code>req.remoteAddr</code> is the client address.</li>
          {#if fileRule}
            <li><code>@record</code> is the record that owns this file, for example <code>auth.id == @record.owner</code>.</li>
          {/if}
          <li>Use <code>==</code>, <code>!=</code>, <code>&amp;&amp;</code>, <code>||</code>, and <code>!</code>. The result must be a boolean.</li>
        </ul>
      </details>
    </div>
  {/if}
</div>

<style>
  .rule {
    display: grid;
    gap: 0.5rem;
    padding: 0.6rem 0;
    border-bottom: 1px solid var(--mb-border);
  }

  .rule:last-of-type {
    border-bottom: 0;
  }

  .rule-head {
    display: grid;
    grid-template-columns: 5rem minmax(0, 14rem);
    align-items: center;
    gap: 0.6rem;
  }

  .rule-body {
    display: grid;
    gap: 0.4rem;
  }

  .rule-body input,
  .rule-body textarea {
    width: 100%;
  }

  .chips {
    display: flex;
    flex-wrap: wrap;
    gap: 0.35rem;
  }

  .chip {
    border: 1px solid var(--mb-border);
    border-radius: 999px;
    background: var(--mb-bg);
    color: var(--mb-muted);
    padding: 0.15rem 0.6rem;
    font-size: 0.8rem;
    cursor: pointer;
  }

  .chip.allow {
    color: var(--mb-ok);
    border-color: var(--mb-ok);
  }

  .chip.exclude {
    color: var(--mb-danger);
    border-color: var(--mb-danger);
  }

  summary {
    cursor: pointer;
  }

  ul {
    margin: 0.3rem 0 0;
    padding-left: 1.1rem;
  }
</style>
