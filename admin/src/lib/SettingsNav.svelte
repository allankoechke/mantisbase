<script lang="ts">
  import { hrefFor } from './router'

  let { section = 'general' }: { section?: string } = $props()

  const items = [
    { id: 'general', href: '/settings', label: 'General', icon: 'general' },
    { id: 'smtp', href: '/settings/smtp', label: 'SMTP', icon: 'smtp' },
    { id: 'oauth', href: '/settings/oauth', label: 'OAuth', icon: 'oauth' },
    { id: 'backups', href: '/settings/backups', label: 'Backups', icon: 'backups' },
    { id: 'updates', href: '/settings/updates', label: 'Updates', icon: 'updates' },
  ] as const
</script>

<nav class="pane" aria-label="Settings">
  <h2>Settings</h2>
  <ul>
    {#each items as item (item.id)}
      <li>
        <a class={['item', section === item.id && 'selected']} href={hrefFor(item.href)}>
          <span class="icon" aria-hidden="true">
            {#if item.icon === 'general'}
              <svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="3" /><path d="M19.4 15a1.7 1.7 0 0 0 .3 1.8l.1.1a2 2 0 1 1-2.8 2.8l-.1-.1a1.7 1.7 0 0 0-1.8-.3 1.7 1.7 0 0 0-1 1.5V21a2 2 0 1 1-4 0v-.1a1.7 1.7 0 0 0-1-1.5 1.7 1.7 0 0 0-1.8.3l-.1.1a2 2 0 1 1-2.8-2.8l.1-.1a1.7 1.7 0 0 0 .3-1.8 1.7 1.7 0 0 0-1.5-1H3a2 2 0 1 1 0-4h.1a1.7 1.7 0 0 0 1.5-1 1.7 1.7 0 0 0-.3-1.8l-.1-.1a2 2 0 1 1 2.8-2.8l.1.1a1.7 1.7 0 0 0 1.8.3H9a1.7 1.7 0 0 0 1-1.5V3a2 2 0 1 1 4 0v.1a1.7 1.7 0 0 0 1 1.5 1.7 1.7 0 0 0 1.8-.3l.1-.1a2 2 0 1 1 2.8 2.8l-.1.1a1.7 1.7 0 0 0-.3 1.8V9c.3.6.9 1 1.5 1H21a2 2 0 1 1 0 4h-.1a1.7 1.7 0 0 0-1.5 1z" /></svg>
            {:else if item.icon === 'smtp'}
              <svg viewBox="0 0 24 24"><rect x="3" y="6" width="18" height="12" rx="2" /><path d="m4 8 8 6 8-6" /></svg>
            {:else if item.icon === 'oauth'}
              <svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="9" /><path d="M8 12h8M12 8v8" /></svg>
            {:else if item.icon === 'backups'}
              <svg viewBox="0 0 24 24"><ellipse cx="12" cy="7" rx="7" ry="3" /><path d="M5 7v10c0 1.7 3.1 3 7 3s7-1.3 7-3V7" /><path d="M5 12c0 1.7 3.1 3 7 3s7-1.3 7-3" /></svg>
            {:else}
              <svg viewBox="0 0 24 24"><path d="M12 4v10" /><path d="m8 10 4 4 4-4" /><path d="M5 19h14" /></svg>
            {/if}
          </span>
          {item.label}
        </a>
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
    display: flex;
    align-items: center;
    gap: 0.55rem;
    text-decoration: none;
    color: inherit;
    border: 1px solid transparent;
    border-radius: 8px;
    padding: 0.55rem 0.7rem;
    font-weight: 600;
  }

  .icon,
  .icon svg {
    width: 18px;
    height: 18px;
    display: block;
    color: var(--mb-accent);
    flex: 0 0 auto;
  }

  .icon svg {
    fill: none;
    stroke: currentColor;
    stroke-width: 1.8;
    stroke-linecap: round;
    stroke-linejoin: round;
  }

  .item:hover,
  .item.selected {
    background: color-mix(in srgb, var(--mb-accent) 14%, transparent);
    border-color: color-mix(in srgb, var(--mb-accent) 45%, var(--mb-border));
  }
</style>
