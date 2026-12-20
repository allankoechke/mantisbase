<script lang="ts">
  import Logo from '../lib/Logo.svelte'
  import { apiRequest, ApiError } from '../lib/api'
  import { navigate } from '../lib/router'

  const token = new URLSearchParams(window.location.search).get('token') ?? ''

  let email = $state('')
  let password = $state('')
  let confirm = $state('')
  let error = $state('')
  let saving = $state(false)

  async function submit(event: Event) {
    event.preventDefault()
    error = ''

    if (password !== confirm) {
      error = 'Passwords do not match.'
      return
    }

    saving = true
    try {
      await apiRequest('/api/v1/sys/admins/setup', {
        method: 'POST',
        token,
        body: { email, password },
      })
      navigate('/login', true)
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Setup failed.'
    } finally {
      saving = false
    }
  }
</script>

<main class="auth-page">
  <section class="card">
    <div class="brand">
      <Logo size={40} />
      <h1>Create admin</h1>
    </div>

    {#if !token}
      <p class="error">This page requires a setup token in the URL, for example `/mb/setup?token=...`.</p>
    {:else}
      <form onsubmit={submit}>
        <label>
          Email
          <input type="email" bind:value={email} required autocomplete="username" />
        </label>
        <label>
          Password
          <input type="password" bind:value={password} required minlength="8" autocomplete="new-password" />
        </label>
        <label>
          Confirm password
          <input type="password" bind:value={confirm} required minlength="8" autocomplete="new-password" />
        </label>
        {#if error}
          <p class="error">{error}</p>
        {/if}
        <button class="primary" type="submit" disabled={saving}>
          {saving ? 'Creating…' : 'Create admin'}
        </button>
      </form>
    {/if}
  </section>
</main>

<style>
  .auth-page {
    min-height: 100vh;
    display: grid;
    place-items: center;
    padding: 1.5rem;
  }

  .card {
    width: min(420px, 100%);
    background: var(--mb-bg-elevated);
    border: 1px solid var(--mb-border);
    border-radius: var(--mb-radius);
    box-shadow: var(--mb-shadow);
    padding: 1.5rem;
    display: grid;
    gap: 1rem;
  }

  .brand {
    display: flex;
    align-items: center;
    gap: 0.75rem;
  }

  h1 {
    margin: 0;
    font-size: 1.35rem;
  }

  form,
  label {
    display: grid;
    gap: 0.4rem;
  }

  form {
    gap: 0.85rem;
  }

  input {
    border: 1px solid var(--mb-border);
    background: var(--mb-bg);
    color: var(--mb-fg);
    border-radius: 8px;
    padding: 0.55rem 0.7rem;
  }

  .primary {
    border: 0;
    border-radius: 8px;
    padding: 0.6rem 0.9rem;
    background: var(--mb-accent);
    color: var(--mb-accent-fg);
    font-weight: 600;
    cursor: pointer;
  }

  .error {
    margin: 0;
    color: var(--mb-danger);
  }
</style>
