<script lang="ts">
  import Logo from '../lib/Logo.svelte'
  import { login } from '../lib/auth.svelte'
  import { ApiError } from '../lib/api'
  import { navigate } from '../lib/router'

  let identity = $state('')
  let password = $state('')
  let error = $state('')
  let saving = $state(false)

  async function submit(event: Event) {
    event.preventDefault()
    error = ''
    saving = true
    try {
      await login(identity, password)
      navigate('/entities', true)
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Login failed.'
    } finally {
      saving = false
    }
  }
</script>

<main class="auth-page">
  <section class="card">
    <div class="brand">
      <Logo size={40} />
      <h1>Admin login</h1>
    </div>
    <form onsubmit={submit}>
      <label>
        Email
        <input type="text" bind:value={identity} required autocomplete="username" />
      </label>
      <label>
        Password
        <input type="password" bind:value={password} required autocomplete="current-password" />
      </label>
      {#if error}
        <p class="error">{error}</p>
      {/if}
      <button class="primary" type="submit" disabled={saving}>
        {saving ? 'Signing in…' : 'Sign in'}
      </button>
    </form>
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
