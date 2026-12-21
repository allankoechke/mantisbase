<script lang="ts">
  import { hrefFor } from './router'

  let { section = 'general' }: { section?: string } = $props()

  const items = [
    { id: 'general', href: '/settings', label: 'General' },
    { id: 'smtp', href: '/settings/smtp', label: 'SMTP' },
    { id: 'oauth', href: '/settings/oauth', label: 'OAuth' },
    { id: 'backups', href: '/settings/backups', label: 'Backups' },
    { id: 'updates', href: '/settings/updates', label: 'Updates' },
  ] as const
</script>

<nav class="pane" aria-label="Settings">
  <h2>Settings</h2>
  <ul>
    {#each items as item (item.id)}
      <li>
        <a class={['item', section === item.id && 'selected']} href={hrefFor(item.href)}>{item.label}</a>
      </li>
    {/each}
  </ul>
</nav>

<style>
  .pane {
    padding: 1rem;
    display: grid;
    gap: 0.75rem;
    align-content: start;
  }

  h2 {
    margin: 0;
    font-size: 1rem;
  }

  ul {
    list-style: none;
    margin: 0;
    padding: 0;
    display: grid;
    gap: 0.3rem;
  }

  .item {
    display: block;
    text-decoration: none;
    color: inherit;
    border: 1px solid transparent;
    border-radius: 8px;
    padding: 0.55rem 0.7rem;
    font-weight: 600;
  }

  .item:hover,
  .item.selected {
    background: color-mix(in srgb, var(--mb-accent) 14%, transparent);
    border-color: color-mix(in srgb, var(--mb-accent) 45%, var(--mb-border));
  }
</style>
