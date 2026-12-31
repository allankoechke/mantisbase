<script lang="ts">
  let {
    page,
    count,
    hasNext,
    onPrev,
    onNext,
    limit = $bindable(),
    sizes = [10, 25, 50, 100, 250, 500],
    max = 500,
    onLimit,
  }: {
    page: number
    count?: number
    hasNext: boolean
    onPrev: () => void
    onNext: () => void
    limit?: number
    sizes?: number[]
    max?: number
    onLimit?: (limit: number) => void
  } = $props()

  let custom = $state(false)

  function apply(next: number) {
    const value = Math.min(max, Math.max(1, Math.round(next)))
    limit = value
    onLimit?.(value)
  }
</script>

<div class="pager">
  {#if limit !== undefined}
    <label class="page-size">
      Per page
      {#if custom}
        <input
          type="number"
          min="1"
          {max}
          step="1"
          value={limit}
          onchange={(event) => {
            const next = Number(event.currentTarget.value)
            if (next > 0) apply(next)
            custom = false
          }}
        />
      {:else}
        <select
          value={String(limit)}
          onchange={(event) => {
            const next = event.currentTarget.value
            if (next === 'custom') custom = true
            else apply(Number(next))
          }}
        >
          {#each [...new Set([...sizes, limit])].sort((a, b) => a - b) as size (size)}
            <option value={String(size)}>{size}</option>
          {/each}
          <option value="custom">Custom…</option>
        </select>
      {/if}
    </label>
  {/if}
  <button class="ghost" type="button" disabled={page <= 1} onclick={onPrev}>Previous</button>
  <span class="muted">
    Page {page}
    {#if count !== undefined}· {count} rows{/if}
    {#if hasNext}· more available{/if}
  </span>
  <button class="ghost" type="button" disabled={!hasNext} onclick={onNext}>Next</button>
</div>

<style>
  .page-size {
    display: flex;
    align-items: center;
    gap: 0.4rem;
    margin-right: auto;
    color: var(--mb-muted);
    font-size: 0.85rem;
  }

  .page-size select,
  .page-size input {
    width: auto;
    height: 2rem;
    padding: 0.2rem 0.5rem;
    font-size: 0.85rem;
  }

  .page-size input {
    width: 5.5rem;
  }
</style>
