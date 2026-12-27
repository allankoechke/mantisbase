<script lang="ts">
  import { untrack } from 'svelte'
  import { apiPatch, errorMessage } from './api'
  import Drawer from './Drawer.svelte'
  import { FILE_RULES, type FileRuleName, type FileRules } from './files'
  import RuleEditor from './RuleEditor.svelte'
  import { describeRule, ruleDraft, rulePayload, sameRule } from './rules'
  import type { AccessRule } from './types'

  let {
    path,
    file,
    known = null,
    defaults = {},
    fields = [],
    onClose,
    onSaved,
  }: {
    path: string
    file: string
    known?: Partial<FileRules> | null
    defaults?: Partial<FileRules>
    fields?: readonly { name: string; type: string; hidden?: boolean }[]
    onClose: () => void
    onSaved?: (rules: FileRules) => void
  } = $props()

  let stored = $state<Partial<FileRules> | null>(untrack(() => known))
  let drafts = $state<Record<FileRuleName, AccessRule>>(
    untrack(() => ({
      get: ruleDraft(known?.get ?? defaults.get),
      update: ruleDraft(known?.update ?? defaults.update),
      delete: ruleDraft(known?.delete ?? defaults.delete),
    })),
  )
  let chosen = $state<Record<FileRuleName, boolean>>({ get: false, update: false, delete: false })
  let error = $state('')
  let saved = $state(false)
  let saving = $state(false)

  const changed = $derived(
    FILE_RULES.filter((name) => (stored ? !sameRule(drafts[name], stored[name] ?? { mode: '' }) : chosen[name])),
  )

  let invalidRules = $state<Partial<Record<FileRuleName, boolean>>>({})
  const blocked = $derived(
    changed.some((name) => {
      const before = stored ? stored[name] : defaults[name]
      return invalidRules[name] && !sameRule(drafts[name], before ?? { mode: '' })
    }),
  )

  async function save(event: Event) {
    event.preventDefault()
    if (blocked) return
    error = ''
    saved = false
    saving = true
    try {
      const body = Object.fromEntries(changed.map((name) => [name, rulePayload(drafts[name])]))
      const result = await apiPatch<{ filename: string; rules: FileRules }>(path, body)
      stored = result.rules
      for (const name of FILE_RULES) drafts[name] = ruleDraft(result.rules[name])
      saved = true
      onSaved?.(result.rules)
    } catch (err) {
      error = errorMessage(err, 'Could not save file rules.')
    } finally {
      saving = false
    }
  }
</script>

<Drawer title="File access rules" open onClose={onClose}>
  <form class="form-grid" onsubmit={save}>
    <p class="mono file-name">{file}</p>
    {#if stored}
      <dl class="current">
        {#each FILE_RULES as name (name)}
          <div><dt>{name}</dt><dd>{describeRule(stored[name])}</dd></div>
        {/each}
      </dl>
    {:else}
      <p class="hint-text">
        The API does not report this file's current rules. Choose the rules to overwrite. The others keep their stored
        values and appear here after saving.
      </p>
    {/if}

    {#each FILE_RULES as name (name)}
      {#if stored}
        <RuleEditor {name} bind:rule={drafts[name]} fileRule {fields} onValidity={(invalid) => (invalidRules[name] = invalid)} />
      {:else}
        <label class="check">
          <input type="checkbox" bind:checked={chosen[name]} />
          Change {name} rule
        </label>
        {#if chosen[name]}
          <RuleEditor {name} bind:rule={drafts[name]} fileRule {fields} onValidity={(invalid) => (invalidRules[name] = invalid)} />
        {/if}
      {/if}
    {/each}

    <p class="hint-text">Custom expressions can use <code>@record</code> to read the record that owns this file.</p>
    {#if blocked}<p class="hint-text error-text">Fix the expression errors before saving.</p>{/if}
    {#if error}<p class="notice bad">{error}</p>{/if}
    {#if saved}<p class="notice">File rules saved.</p>{/if}
    <div class="dialog-actions">
      <button class="ghost" type="button" onclick={onClose}>Close</button>
      <button class="primary" type="submit" disabled={saving || blocked || changed.length === 0}>
        {saving ? 'Saving…' : 'Save rules'}
      </button>
    </div>
  </form>
</Drawer>

<style>
  .file-name {
    margin: 0;
    word-break: break-all;
  }

  .current {
    margin: 0;
    display: grid;
    gap: 0.25rem;
    font-size: 0.85rem;
  }

  .current div {
    display: grid;
    grid-template-columns: 5rem 1fr;
    gap: 0.6rem;
  }

  dt {
    color: var(--mb-muted);
  }

  dd {
    margin: 0;
    word-break: break-word;
  }
</style>
