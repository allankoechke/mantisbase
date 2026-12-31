<script lang="ts">
  import IconBtn from './IconBtn.svelte'
  import { indexDraft, type IndexDraft } from './indexes'

  let {
    indexes = $bindable(),
    columns,
    entity = '',
  }: {
    indexes: IndexDraft[]
    columns: string[]
    entity?: string
  } = $props()

  function add() {
    const base = `idx_${entity || 'entity'}_${indexes.length + 1}`.slice(0, 64)
    indexes = [...indexes, indexDraft({ name: base, columns: [] })]
  }

  function addColumn(index: IndexDraft, select: HTMLSelectElement) {
    if (select.value) index.columns = [...index.columns, select.value]
    select.value = ''
  }

  function move(index: IndexDraft, position: number, delta: number) {
    const next = [...index.columns]
    const target = position + delta
    if (target < 0 || target >= next.length) return
    ;[next[position], next[target]] = [next[target], next[position]]
    index.columns = next
  }
</script>

<div class="form-grid">
  {#if indexes.length === 0}
    <p class="hint-text">No indexes.</p>
  {/if}
  {#each indexes as index, i (index.key)}
    <div class="field-card">
      <div class="index-head">
        <input type="text" bind:value={indexes[i].name} maxlength="64" placeholder="index_name" aria-label={`Index ${i + 1} name`} />
        <label class="check">
          <input type="checkbox" bind:checked={indexes[i].unique} />
          Unique
        </label>
        <IconBtn
          icon="delete"
          label={`Remove index ${index.name || i + 1}`}
          tone="delete"
          onclick={() => (indexes = indexes.filter((item) => item.key !== index.key))}
        />
      </div>
      <div class="columns">
        {#each index.columns as column, position (column)}
          <span class={['column', !columns.includes(column) && 'missing']}>
            {column}
            {#if position > 0}
              <button type="button" aria-label={`Move ${column} earlier`} onclick={() => move(indexes[i], position, -1)}>‹</button>
            {/if}
            {#if position < index.columns.length - 1}
              <button type="button" aria-label={`Move ${column} later`} onclick={() => move(indexes[i], position, 1)}>›</button>
            {/if}
            <button
              type="button"
              aria-label={`Remove ${column} from index`}
              onclick={() => (indexes[i].columns = index.columns.filter((item) => item !== column))}
            >
              ×
            </button>
          </span>
        {/each}
        {#if columns.some((column) => !index.columns.includes(column))}
          <select aria-label={`Add column to index ${i + 1}`} onchange={(event) => addColumn(indexes[i], event.currentTarget)}>
            <option value="">+ Column</option>
            {#each columns.filter((column) => !index.columns.includes(column)) as column (column)}
              <option value={column}>{column}</option>
            {/each}
          </select>
        {/if}
      </div>
    </div>
  {/each}
  <div>
    <button class="ghost" type="button" onclick={add}>+ Add index</button>
  </div>
</div>

<style>
  .index-head {
    display: grid;
    grid-template-columns: minmax(0, 1fr) auto auto;
    align-items: center;
    gap: 0.6rem;
  }

  .columns {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 0.4rem;
  }

  .columns select {
    width: auto;
    height: 1.9rem;
    padding: 0.15rem 0.5rem;
    font-size: 0.85rem;
  }

  .column {
    display: inline-flex;
    align-items: center;
    gap: 0.15rem;
    padding: 0.15rem 0.3rem 0.15rem 0.55rem;
    border: 1px solid var(--mb-border);
    border-radius: 999px;
    background: var(--mb-bg-elevated);
    font-size: 0.85rem;
  }

  .column.missing {
    border-color: var(--mb-danger);
    color: var(--mb-danger);
  }

  .column button {
    border: 0;
    background: transparent;
    color: var(--mb-muted);
    cursor: pointer;
    padding: 0 0.2rem;
  }
</style>
