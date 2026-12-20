<script lang="ts">
  import Logo from './lib/Logo.svelte'
  import { applyTheme, readStoredTheme, type ThemeName } from './lib/theme'

  let theme = $state<ThemeName>(readStoredTheme())

  $effect(() => {
    applyTheme(theme)
  })

  function toggleTheme() {
    theme = theme === 'dark' ? 'light' : 'dark'
  }
</script>

<main class="shell">
  <div class="brand">
    <Logo size={48} />
    <h1>Mantis<span>Base</span></h1>
  </div>
  <p>Dashboard shell is running.</p>
  <button class="theme-toggle" type="button" onclick={toggleTheme}>
    {theme === 'dark' ? 'Light theme' : 'Dark theme'}
  </button>
</main>
