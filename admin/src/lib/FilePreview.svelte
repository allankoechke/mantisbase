<script lang="ts">
  import { contentTypeOf, fileNames, fileUrl, isImageType, isInlineSafe } from './files'

  let {
    entity,
    value,
    compact = false,
    onRules,
  }: {
    entity: string
    value: unknown
    compact?: boolean
    onRules?: (file: string) => void
  } = $props()

  const names = $derived(fileNames(value))
  const shown = $derived(compact ? names.slice(0, 3) : names)
</script>

{#if names.length === 0}
  —
{:else}
  <span class={['files', compact && 'compact']}>
    {#each shown as file (file)}
      {@render item(file, fileUrl(entity, file), contentTypeOf(file))}
    {/each}
    {#if names.length > shown.length}
      <span class="muted">+{names.length - shown.length}</span>
    {/if}
  </span>
{/if}

{#snippet item(file: string, url: string, type: string)}
  <span class="file">
    {#if isImageType(type)}
      <a href={url} target="_blank" rel="noreferrer" title={file}>
        <img src={url} alt={file} loading="lazy" />
      </a>
    {/if}
    {#if !compact || !isImageType(type)}
      <a class="name link" href={url} target={isInlineSafe(type) ? '_blank' : undefined} rel="noreferrer" download={isInlineSafe(type) ? undefined : file}>
        {file}
      </a>
    {/if}
    {#if !compact}
      <a class="action link" href={url} download={file} aria-label={`Download ${file}`}>Download</a>
      {#if onRules}
        <button class="ghost action" type="button" aria-label={`Rules for ${file}`} onclick={() => onRules(file)}>Rules</button>
      {/if}
    {/if}
  </span>
{/snippet}

<style>
  .files {
    display: grid;
    gap: 0.4rem;
  }

  .files.compact {
    display: flex;
    align-items: center;
    flex-wrap: wrap;
    gap: 0.3rem;
  }

  .file {
    display: flex;
    align-items: center;
    gap: 0.5rem;
    min-width: 0;
  }

  img {
    display: block;
    width: 56px;
    height: 56px;
    object-fit: cover;
    border-radius: 6px;
    border: 1px solid var(--mb-border);
  }

  .compact img {
    width: 32px;
    height: 32px;
    border-radius: 4px;
  }

  .name {
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    max-width: 16rem;
    flex: 1 1 auto;
  }

  .action {
    font-size: 0.8rem;
    flex: 0 0 auto;
  }

  button.action {
    min-height: 0;
    padding: 0.15rem 0.5rem;
  }
</style>
