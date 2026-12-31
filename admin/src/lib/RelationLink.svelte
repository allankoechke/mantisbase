<script lang="ts">
  import { formatValue, recordLabel, type RecordRow } from './records'
  import { followLink, hrefFor, recordPath } from './router'
  import type { ForeignKey } from './types'

  let { relation, value }: { relation: ForeignKey; value: unknown } = $props()

  const expanded = $derived(
    value && typeof value === 'object' && !Array.isArray(value) ? (value as RecordRow) : null,
  )
  const targetId = $derived.by(() => {
    if (expanded) return expanded.id
    if (value === null || value === undefined || value === '') return undefined
    return !relation.field || relation.field === 'id' ? value : undefined
  })
  const path = $derived(targetId === undefined || targetId === null ? '' : recordPath(relation.entity, targetId))
</script>

{#if path}
  <a class="link" href={hrefFor(path)} title={`${relation.entity} ${String(targetId)}`} onclick={(event) => followLink(event, path)}>
    {expanded ? recordLabel(expanded) : formatValue(value)}
  </a>
{:else}
  {formatValue(value)}
{/if}
