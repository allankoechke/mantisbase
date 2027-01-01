<script lang="ts">
  import { confirmState, settleConfirm } from './confirm.svelte'

  let dialog = $state<HTMLDialogElement | null>(null)

  $effect(() => {
    if (!dialog) return
    if (confirmState.request && !dialog.open) dialog.showModal()
    if (!confirmState.request && dialog.open) dialog.close()
  })
</script>

<dialog
  bind:this={dialog}
  class="confirm-dialog"
  aria-labelledby="confirm-title"
  oncancel={(event) => {
    event.preventDefault()
    settleConfirm(false)
  }}
  onkeydown={(event) => {
    if (event.key === 'Escape') event.stopPropagation()
  }}
>
  {#if confirmState.request}
    <h2 id="confirm-title">{confirmState.request.title}</h2>
    <p>{confirmState.request.message}</p>
    <div class="confirm-actions">
      <button class="btn ghost" type="button" onclick={() => settleConfirm(false)}>Cancel</button>
      <button
        class={['btn', confirmState.request.danger ? 'danger' : 'primary']}
        type="button"
        onclick={() => settleConfirm(true)}
      >
        {confirmState.request.confirmLabel}
      </button>
    </div>
  {/if}
</dialog>

<style>
  .confirm-dialog {
    width: min(26rem, calc(100vw - 2rem));
    border: 1px solid var(--mb-border);
    border-radius: 14px;
    background: var(--mb-bg-elevated);
    color: var(--mb-fg);
    padding: 1.25rem;
    box-shadow: var(--mb-shadow);
  }

  .confirm-dialog::backdrop {
    background: rgba(14, 26, 20, 0.45);
  }

  h2 {
    font-size: 1.05rem;
    margin: 0 0 0.5rem;
  }

  p {
    color: var(--mb-muted);
    margin: 0 0 1.1rem;
    overflow-wrap: anywhere;
  }

  .confirm-actions {
    display: flex;
    justify-content: flex-end;
    gap: 0.5rem;
  }
</style>
