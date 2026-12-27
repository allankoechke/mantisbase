<script lang="ts">
  import {
    acceptList,
    checkUpload,
    contentTypeOf,
    fileHint,
    fileUrl,
    isImageType,
    maxFiles,
    resultingCount,
    type FileDraft,
  } from './files'
  import { formatBytes } from './records'
  import { isMultiFile, type SchemaField } from './types'

  let {
    field,
    entity,
    existing = [],
    draft = $bindable(),
  }: {
    field: SchemaField
    entity: string
    existing?: string[]
    draft: FileDraft
  } = $props()

  let error = $state('')
  const multi = $derived(isMultiFile(field))
  const count = $derived(resultingCount(existing, draft))

  function choose(event: Event) {
    const input = event.currentTarget as HTMLInputElement
    const chosen = Array.from(input.files ?? [])
    input.value = ''
    error = ''
    if (chosen.length === 0) return
    for (const file of chosen) {
      const problem = checkUpload(field, file)
      if (problem) {
        error = problem
        return
      }
    }
    const next = multi ? [...draft.added, ...chosen] : chosen.slice(0, 1)
    const candidate = { ...draft, added: next, clear: false, replace: multi ? draft.replace : existing.length > 0 }
    if (resultingCount(existing, candidate) > maxFiles(field)) {
      error = `${field.name} accepts at most ${maxFiles(field)} files.`
      return
    }
    draft = candidate
  }

  function toggleRemove(name: string) {
    error = ''
    draft.removed = draft.removed.includes(name) ? draft.removed.filter((item) => item !== name) : [...draft.removed, name]
  }

  function dropAdded(index: number) {
    error = ''
    draft.added = draft.added.filter((_, i) => i !== index)
  }

  function toggleReplace() {
    error = ''
    draft = { ...draft, replace: !draft.replace, clear: false, removed: [] }
  }

  function toggleClear() {
    error = ''
    draft = { added: [], removed: [], replace: false, clear: !draft.clear }
  }
</script>

<div class="stack-label file-input">
  <span>{field.name}{field.required ? ' *' : ''}</span>

  {#if existing.length > 0}
    <ul>
      {#each existing as name (name)}
        <li class={[draft.clear || draft.replace || draft.removed.includes(name) ? 'gone' : '']}>
          {#if isImageType(contentTypeOf(name))}
            <img src={fileUrl(entity, name)} alt="" loading="lazy" />
          {/if}
          <a class="link name" href={fileUrl(entity, name)} target="_blank" rel="noreferrer">{name}</a>
          {#if multi && !draft.replace && !draft.clear}
            <button class="ghost small" type="button" aria-label={`${draft.removed.includes(name) ? 'Keep' : 'Remove'} ${name}`} onclick={() => toggleRemove(name)}>
              {draft.removed.includes(name) ? 'Keep' : 'Remove'}
            </button>
          {/if}
        </li>
      {/each}
    </ul>
    <div class="actions">
      {#if multi}
        <button class="ghost small" type="button" aria-pressed={draft.replace} onclick={toggleReplace}>
          {draft.replace ? 'Keep existing files' : 'Replace all'}
        </button>
      {/if}
      {#if !field.required}
        <button class="ghost small" type="button" aria-pressed={draft.clear} onclick={toggleClear}>
          {draft.clear ? 'Undo clear' : multi ? 'Clear all' : 'Clear'}
        </button>
      {/if}
    </div>
  {/if}

  {#if draft.added.length > 0}
    <ul>
      {#each draft.added as file, index (index)}
        <li>
          <span class="badge ok">new</span>
          <span class="name">{file.name}</span>
          <span class="muted">{formatBytes(file.size)}</span>
          <button class="ghost small" type="button" aria-label={`Remove ${file.name}`} onclick={() => dropAdded(index)}>Remove</button>
        </li>
      {/each}
    </ul>
  {/if}

  {#if !draft.clear}
    <label class="picker">
      <span class="hint-text">
        {existing.length === 0 ? (multi ? 'Add files' : 'Choose a file') : multi && !draft.replace ? 'Add more files' : 'Replace with'}
      </span>
      <input type="file" multiple={multi} accept={acceptList(field)} aria-label={`Upload ${field.name}`} onchange={choose} />
    </label>
  {/if}

  <span class="hint-text">{fileHint(field)}{multi ? ` · ${count} selected` : ''}</span>
  {#if error}<span class="notice bad">{error}</span>{/if}
</div>

<style>
  ul {
    list-style: none;
    margin: 0;
    padding: 0;
    display: grid;
    gap: 0.3rem;
  }

  li {
    display: flex;
    align-items: center;
    gap: 0.5rem;
    font-size: 0.85rem;
  }

  li.gone .name {
    text-decoration: line-through;
    opacity: 0.55;
  }

  li.gone img {
    opacity: 0.4;
  }

  img {
    width: 32px;
    height: 32px;
    object-fit: cover;
    border-radius: 4px;
  }

  .name {
    flex: 1;
    min-width: 0;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .actions {
    display: flex;
    gap: 0.4rem;
  }

  .picker {
    display: grid;
    gap: 0.2rem;
  }

  .small {
    min-height: 0;
    padding: 0.15rem 0.5rem;
    font-size: 0.8rem;
  }
</style>
