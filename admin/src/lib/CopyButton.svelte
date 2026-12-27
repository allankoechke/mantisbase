<script lang="ts">
  let { value, label = 'Copy' }: { value: string; label?: string } = $props()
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

<button class="btn ghost copy-btn" type="button" onclick={copy}>
  {status === 'copied' ? 'Copied' : status === 'failed' ? 'Copy failed' : label}
</button>

<style>
  .copy-btn {
    padding: 0.3rem 0.6rem;
    font-size: 0.8rem;
    white-space: nowrap;
  }
</style>
