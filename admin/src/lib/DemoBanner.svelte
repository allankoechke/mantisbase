<script lang="ts">
  import CopyButton from './CopyButton.svelte'
  import { authState } from './auth.svelte'
  import { DEMO_EMAIL, DEMO_PASSWORD } from './demo'
</script>

<aside class="demo-banner" aria-label="Demo site">
  <strong>Demo site</strong>
  {#if authState.authenticated}
    <span>All data on this demo site is reset every 30 minutes.</span>
  {:else if authState.ready}
    <span class="credential">
      <span class="label">Email</span>
      <code>{DEMO_EMAIL}</code>
      <CopyButton value={DEMO_EMAIL} ariaLabel="Copy demo email" />
    </span>
    <span class="credential">
      <span class="label">Password</span>
      <code>{DEMO_PASSWORD}</code>
      <CopyButton value={DEMO_PASSWORD} ariaLabel="Copy demo password" />
    </span>
  {/if}
</aside>

<style>
  .demo-banner {
    flex: none;
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    justify-content: center;
    gap: 0.4rem 1.25rem;
    padding: 0.4rem 1rem;
    background: color-mix(in srgb, var(--mb-accent) 16%, var(--mb-bg-elevated));
    border-bottom: 1px solid color-mix(in srgb, var(--mb-accent) 45%, var(--mb-border));
    color: var(--mb-fg);
    font-size: 0.85rem;
  }

  strong {
    color: var(--mbs-warning);
  }

  .credential {
    display: inline-flex;
    align-items: center;
    gap: 0.45rem;
    min-width: 0;
  }

  .label {
    color: var(--mb-muted);
  }

  code {
    font-family: var(--mb-mono);
    overflow-wrap: anywhere;
    user-select: all;
  }

  .credential :global(.copy-btn) {
    min-height: 26px;
    padding: 0.1rem 0.5rem;
    font-size: 0.75rem;
  }
</style>
