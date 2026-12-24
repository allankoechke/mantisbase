<script lang="ts">
  let {
    icon,
    label,
    tone = 'neutral',
    disabled = false,
    href = '',
    type = 'button',
    onclick,
  }: {
    icon:
      | 'edit'
      | 'delete'
      | 'view'
      | 'reload'
      | 'settings'
      | 'docs'
      | 'back'
      | 'plus'
      | 'revoke'
      | 'key'
      | 'close'
    label: string
    tone?: 'neutral' | 'edit' | 'delete' | 'view' | 'accent'
    disabled?: boolean
    href?: string
    type?: 'button' | 'submit'
    onclick?: (event: MouseEvent) => void
  } = $props()
</script>

{#snippet glyph()}
  <svg viewBox="0 0 24 24" aria-hidden="true">
    {#if icon === 'edit'}
      <path d="M4 20h4l10.5-10.5-4-4L4 16v4z" />
      <path d="M13.5 6.5l4 4" />
    {:else if icon === 'delete' || icon === 'revoke'}
      <path d="M5 7h14" />
      <path d="M9 7V5h6v2" />
      <path d="M8 7l1 12h6l1-12" />
    {:else if icon === 'view'}
      <path d="M2 12s4-7 10-7 10 7 10 7-4 7-10 7S2 12 2 12z" />
      <circle cx="12" cy="12" r="3" />
    {:else if icon === 'docs'}
      <path d="M7 4h7l4 4v12H7z" />
      <path d="M14 4v4h4" />
      <path d="M10 12h6M10 16h6" />
    {:else if icon === 'reload'}
      <path d="M20 12a8 8 0 1 1-2.3-5.6" />
      <path d="M20 5v5h-5" />
    {:else if icon === 'settings'}
      <circle cx="12" cy="12" r="3" />
      <path d="M19.4 15a1.7 1.7 0 0 0 .3 1.8l.1.1a2 2 0 1 1-2.8 2.8l-.1-.1a1.7 1.7 0 0 0-1.8-.3 1.7 1.7 0 0 0-1 1.5V21a2 2 0 1 1-4 0v-.1a1.7 1.7 0 0 0-1-1.5 1.7 1.7 0 0 0-1.8.3l-.1.1a2 2 0 1 1-2.8-2.8l.1-.1a1.7 1.7 0 0 0 .3-1.8 1.7 1.7 0 0 0-1.5-1H3a2 2 0 1 1 0-4h.1a1.7 1.7 0 0 0 1.5-1 1.7 1.7 0 0 0-.3-1.8l-.1-.1a2 2 0 1 1 2.8-2.8l.1.1a1.7 1.7 0 0 0 1.8.3H9a1.7 1.7 0 0 0 1-1.5V3a2 2 0 1 1 4 0v.1a1.7 1.7 0 0 0 1 1.5 1.7 1.7 0 0 0 1.8-.3l.1-.1a2 2 0 1 1 2.8 2.8l-.1.1a1.7 1.7 0 0 0-.3 1.8V9c.3.6.9 1 1.5 1H21a2 2 0 1 1 0 4h-.1a1.7 1.7 0 0 0-1.5 1z" />
    {:else if icon === 'back'}
      <path d="M15 6l-6 6 6 6" />
    {:else if icon === 'plus'}
      <path d="M12 5v14M5 12h14" />
    {:else if icon === 'key'}
      <circle cx="8" cy="15" r="3.5" />
      <path d="M11 13.5 20 5.5M16.5 6.5 19 9" />
    {:else}
      <path d="M6 6l12 12M18 6L6 18" />
    {/if}
  </svg>
{/snippet}

{#if href}
  <a class={['icon-btn', tone]} {href} title={label} aria-label={label}>
    {@render glyph()}
  </a>
{:else}
  <button class={['icon-btn', tone]} {type} {disabled} title={label} aria-label={label} {onclick}>
    {@render glyph()}
  </button>
{/if}
