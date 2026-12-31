<script lang="ts">
  import { onMount } from 'svelte'
  import { ADMIN_ENTITY } from '../lib/apiKeys'
  import ApiKeysPanel from '../lib/ApiKeysPanel.svelte'
  import { loadSchemas, schemaState } from '../lib/schemas.svelte'

  let {
    createTick = 0,
  }: {
    createTick?: number
  } = $props()

  let entity = $state(ADMIN_ENTITY)
  const authEntities = $derived(
    schemaState.items
      .filter((item) => item.schema.type === 'auth' && item.schema.has_api !== false)
      .map((item) => item.schema.name),
  )

  onMount(() => {
    void loadSchemas().catch(() => {})
  })
</script>

<section class="sys-page">
  <ApiKeysPanel {entity} {createTick} showCreate={false}>
    {#snippet leading()}
      <select bind:value={entity} aria-label="API key owner entity">
        <option value={ADMIN_ENTITY}>Admins</option>
        {#each authEntities as name (name)}
          <option value={name}>{name}</option>
        {/each}
      </select>
    {/snippet}
  </ApiKeysPanel>
</section>
