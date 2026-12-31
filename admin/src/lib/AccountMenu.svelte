<script lang="ts">
  import AdminAvatar from './AdminAvatar.svelte'
  import type { AdminUser } from './auth.svelte'
  import { followLink, hrefFor } from './router'

  let {
    user,
    onLogout,
  }: {
    user: AdminUser
    onLogout: () => void
  } = $props()

  let open = $state(false)
  let root = $state<HTMLElement | null>(null)
  let trigger = $state<HTMLButtonElement | null>(null)

  function close(restoreFocus = false) {
    if (!open) return
    open = false
    if (restoreFocus) trigger?.focus()
  }

  function toggle() {
    open = !open
  }

  function onWindowPointer(event: PointerEvent) {
    if (!open) return
    if (root && event.target instanceof Node && root.contains(event.target)) return
    close()
  }

  function onWindowKey(event: KeyboardEvent) {
    if (event.key === 'Escape' && open) {
      event.preventDefault()
      close(true)
    }
  }

  async function logout() {
    close()
    onLogout()
  }
</script>

<svelte:window onpointerdown={onWindowPointer} onkeydown={onWindowKey} />

<div class="account-menu" bind:this={root}>
  <button
    class="account"
    type="button"
    bind:this={trigger}
    title={user.email}
    aria-label="Account menu"
    aria-haspopup="menu"
    aria-expanded={open}
    onclick={toggle}
  >
    <AdminAvatar value={user.avatar_url} size={32} />
  </button>

  {#if open}
    <div class="popup" role="menu" aria-label="Account">
      <div class="who">
        <AdminAvatar value={user.avatar_url} size={36} />
        <div class="meta">
          <strong>{user.email}</strong>
          <span>Signed in</span>
        </div>
      </div>
      <a
        class="item"
        role="menuitem"
        href={hrefFor('/admins')}
        onclick={(event) => {
          followLink(event, '/admins')
          close()
        }}
      >Profile</a>
      <button class="item" type="button" role="menuitem" onclick={logout}>Log out</button>
    </div>
  {/if}
</div>

<style>
  .account-menu {
    position: relative;
    flex: none;
  }

  .account {
    display: flex;
    padding: 0;
    border: 0;
    border-radius: 50%;
    background: transparent;
    cursor: pointer;
    box-shadow: 0 0 0 1px var(--mb-border);
  }

  .account:hover,
  .account:focus-visible,
  .account[aria-expanded='true'] {
    box-shadow: 0 0 0 2px var(--mb-accent);
  }

  .popup {
    position: absolute;
    top: calc(100% + 0.45rem);
    right: 0;
    z-index: 30;
    width: min(260px, calc(100vw - 5.5rem));
    padding: 0.45rem;
    border: 1px solid var(--mb-border);
    border-radius: var(--mb-radius);
    background: var(--mb-bg-elevated);
    box-shadow: var(--mb-shadow);
    display: flex;
    flex-direction: column;
    gap: 0.2rem;
  }

  .who {
    display: flex;
    align-items: center;
    gap: 0.65rem;
    padding: 0.45rem 0.5rem 0.6rem;
    border-bottom: 1px solid var(--mb-border);
    margin-bottom: 0.15rem;
  }

  .meta {
    min-width: 0;
    display: flex;
    flex-direction: column;
    gap: 0.05rem;
  }

  .meta strong {
    font-size: 0.88rem;
    font-weight: 600;
    overflow-wrap: anywhere;
  }

  .meta span {
    color: var(--mb-muted);
    font-size: 0.75rem;
  }

  .item {
    display: flex;
    align-items: center;
    width: 100%;
    border: 0;
    border-radius: 7px;
    padding: 0.5rem 0.6rem;
    background: transparent;
    color: var(--mb-fg);
    font: inherit;
    font-size: 0.9rem;
    text-align: left;
    text-decoration: none;
    cursor: pointer;
  }

  .item:hover,
  .item:focus-visible {
    background: color-mix(in srgb, var(--mb-fg) 7%, transparent);
  }
</style>
