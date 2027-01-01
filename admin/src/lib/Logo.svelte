<script lang="ts">
  let { size = 40, variant = 'mark' }: { size?: number; variant?: 'mark' | 'icon' } = $props()
</script>

{#if variant === 'icon'}
  <img
    class="logo icon"
    src="/mb/mantisbase.svg"
    width={size}
    height={size}
    alt=""
    aria-hidden="true"
  />
{:else}
  <span
    class="logo mark"
    style={`width:${size}px;height:${size}px`}
    aria-hidden="true"
  ></span>
{/if}

<style>
  .logo {
    display: inline-block;
    flex: 0 0 auto;
  }

  .mark {
    background: var(--mb-logo);
    mask: url("/mb/mantisbase-nbg.svg") center / contain no-repeat;
    -webkit-mask: url("/mb/mantisbase-nbg.svg") center / contain no-repeat;
  }

  .icon {
    border-radius: 22%;
  }

  :global(:root[data-theme="dark"]) .icon {
    filter: drop-shadow(0 0 0.6px color-mix(in srgb, var(--mb-fg) 55%, transparent));
  }
</style>
