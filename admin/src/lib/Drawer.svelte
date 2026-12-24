<script lang="ts">
  import type { Snippet } from 'svelte'
  import IconBtn from './IconBtn.svelte'

  let {
    title,
    open = false,
    wide = false,
    xl = false,
    onClose,
    children,
  }: {
    title: string
    open?: boolean
    wide?: boolean
    xl?: boolean
    onClose: () => void
    children: Snippet
  } = $props()

  function onKey(event: KeyboardEvent) {
    if (event.key === 'Escape') onClose()
  }

  function stop(event: Event) {
    event.stopPropagation()
  }
</script>

<svelte:window
  onkeydown={(event) => {
    if (open) onKey(event)
  }}
/>

{#if open}
  <div class="drawer-backdrop" role="presentation" onclick={onClose}>
    <div
      class={['drawer', wide && 'wide', xl && 'xl']}
      role="dialog"
      aria-modal="true"
      aria-label={title}
      tabindex="-1"
      onclick={stop}
      onkeydown={stop}
    >
      <header class="drawer-head">
        <h2>{title}</h2>
        <IconBtn icon="close" label="Close" onclick={onClose} />
      </header>
      <div class="drawer-body">
        {@render children()}
      </div>
    </div>
  </div>
{/if}
