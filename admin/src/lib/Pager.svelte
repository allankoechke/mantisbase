<script lang="ts">
  let {
    page,
    count,
    hasNext,
    onPrev,
    onNext,
    limit = $bindable(),
    sizes = [10, 25, 50, 100, 250, 500],
    onLimit,
  }: {
    page: number
    count?: number
    hasNext: boolean
    onPrev: () => void
    onNext: () => void
    limit?: number
    sizes?: number[]
    onLimit?: (limit: number) => void
  } = $props()
</script>

<div class="pager">
  {#if limit !== undefined}
    <label class="page-size">
      Per page
      <select
        bind:value={limit}
        onchange={() => {
          if (limit !== undefined) onLimit?.(limit)
        }}
      >
        {#each sizes as size (size)}
          <option value={size}>{size}</option>
        {/each}
      </select>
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

  .page-size select {
    width: auto;
    padding: 0.3rem 0.5rem;
  }
</style>
