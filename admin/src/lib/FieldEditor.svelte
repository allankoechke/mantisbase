<script lang="ts">
  import type { FieldDraft } from './fieldDraft'
  import { FIELD_TYPES, INT_PRECISIONS, type SchemaRecord } from './types'

  let {
    field = $bindable(),
    schemas = [],
    showSqliteHint = false,
    nameRequired = true,
    optionsOnly = false,
  }: {
    field: FieldDraft
    schemas?: SchemaRecord[]
    showSqliteHint?: boolean
    nameRequired?: boolean
    optionsOnly?: boolean
  } = $props()

  const constraintChange = $derived(field.required || field.unique || Boolean(field.fkEntity))
</script>

<div class="form-grid">
  {#if !optionsOnly}
    <label class="stack-label">Name <input type="text" bind:value={field.name} required={nameRequired} /></label>
    <label class="stack-label">
      Type
      <select bind:value={field.type}>
        {#each FIELD_TYPES as item (item)}
          <option value={item}>{item}</option>
        {/each}
      </select>
    </label>
  {/if}
  {#if field.type === 'int'}
    <label class="stack-label">
      Precision
      <select bind:value={field.precision}>
        {#each INT_PRECISIONS as item (item)}
          <option value={item}>{item}</option>
        {/each}
      </select>
    </label>
  {/if}
  {#if field.type === 'file'}
    <label class="toggle-row">
      <span>Multiple files</span>
      <input class="switch" type="checkbox" bind:checked={field.multiple} />
    </label>
  {/if}
  <label class="toggle-row">
    <span>Required</span>
    <input class="switch" type="checkbox" bind:checked={field.required} />
  </label>
  <label class="toggle-row">
    <span>Unique</span>
    <input class="switch" type="checkbox" bind:checked={field.unique} />
  </label>
  <label class="toggle-row">
    <span>Hidden</span>
    <input class="switch" type="checkbox" bind:checked={field.hidden} />
  </label>
  <label class="toggle-row">
    <span>Writable</span>
    <input class="switch" type="checkbox" bind:checked={field.writable} />
  </label>
  <label class="stack-label">
    Validator
    <select bind:value={field.validator}>
      <option value="">none</option>
      <option value="@email">@email</option>
      <option value="@password">@password</option>
      <option value="@password-long">@password-long</option>
    </select>
  </label>
  <label class="stack-label">
    Foreign key entity
    <select bind:value={field.fkEntity}>
      <option value="">none</option>
      {#each schemas as item (item.id)}
        <option value={item.schema.name}>{item.schema.name}</option>
      {/each}
    </select>
  </label>
  {#if field.fkEntity}
    <label class="stack-label">FK field <input bind:value={field.fkField} /></label>
    <label class="stack-label">
      On delete
      <select bind:value={field.fkOnDelete}>
        <option>RESTRICT</option>
        <option>CASCADE</option>
        <option>SET NULL</option>
      </select>
    </label>
  {/if}
  {#if showSqliteHint && constraintChange}
    <p class="muted">On SQLite, required/unique/FK changes rebuild the table and return 400 if existing rows cannot satisfy the change.</p>
  {/if}
</div>
