<script lang="ts">
  import { avatarSrc } from './avatars'

  let { value, size = 28 }: { value?: string | null; size?: number } = $props()
  const src = $derived(avatarSrc(value))
</script>

<span class="admin-avatar" style:width="{size}px" style:height="{size}px" aria-hidden="true">
  {#if src}
    <img {src} alt="" referrerpolicy="no-referrer" />
  {:else}
    <svg viewBox="0 0 24 24"><circle cx="12" cy="9" r="3.5" /><path d="M5 20c1.2-3.4 3.8-5 7-5s5.8 1.6 7 5" /></svg>
  {/if}
</span>

<style>
  .admin-avatar {
    display: inline-grid;
    place-items: center;
    flex: 0 0 auto;
    overflow: hidden;
    border-radius: 50%;
    background: color-mix(in srgb, var(--mb-muted) 22%, var(--mb-bg-elevated));
    color: var(--mb-muted);
  }

  img {
    width: 100%;
    height: 100%;
    object-fit: cover;
    display: block;
  }

  svg {
    width: 62%;
    height: 62%;
    fill: none;
    stroke: currentColor;
    stroke-width: 1.8;
    stroke-linecap: round;
  }
</style>
