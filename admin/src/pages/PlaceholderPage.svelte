<script lang="ts">
  let { title, detail }: { title: string; detail: string } = $props()
</script>

<main class="page">
  <h1>{title}</h1>
  <p>{detail}</p>
</main>

<style>
  .page {
    min-height: 100vh;
    display: grid;
    place-content: center;
    gap: 0.4rem;
    text-align: center;
    padding: 2rem;
  }

  h1,
  p {
    margin: 0;
  }

  p {
    color: var(--mb-muted);
  }
</style>
