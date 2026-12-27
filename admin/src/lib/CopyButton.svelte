<script lang="ts">
  let { value, label = 'Copy', ariaLabel }: { value: string; label?: string; ariaLabel?: string } = $props()
  let status = $state<'idle' | 'copied' | 'failed'>('idle')

  async function copy() {
    try {
      await navigator.clipboard.writeText(value)
      status = 'copied'
    } catch {
      const area = document.createElement('textarea')
      area.value = value
      document.body.appendChild(area)
      area.select()
      status = document.execCommand('copy') ? 'copied' : 'failed'
      area.remove()
    }
    setTimeout(() => (status = 'idle'), 1500)
  }
</script>

<button
  class="btn ghost copy-btn"
  type="button"
  aria-label={status === 'idle' ? ariaLabel : undefined}
  title={ariaLabel}
  onclick={copy}
>
  {status === 'copied' ? 'Copied' : status === 'failed' ? 'Copy failed' : label}
</button>

<style>
  .copy-btn {
    min-height: 32px;
    padding: 0.2rem 0.6rem;
    font-size: 0.8rem;
    white-space: nowrap;
  }

  :global(.toolbar) > .copy-btn {
    min-height: var(--mb-control-h);
  }
</style>
