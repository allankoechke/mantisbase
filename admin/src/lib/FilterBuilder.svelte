<script lang="ts">
  import IconBtn from './IconBtn.svelte'
  import { defaultValue, MAX_IN_VALUES, MAX_LIKE_LENGTH, newCondition, OP_LABELS, operatorsFor, type FilterCondition, type FilterOp } from './query'
  import type { SchemaField } from './types'

  let {
    fields,
    conditions = $bindable(),
    error = '',
    onApply,
    onClose,
  }: {
    fields: SchemaField[]
    conditions: FilterCondition[]
    error?: string
    onApply: () => void
    onClose: () => void
  } = $props()

  function fieldOf(condition: FilterCondition): SchemaField {
    return fields.find((field) => field.name === condition.field) ?? fields[0]
  }

  function changeField(condition: FilterCondition, name: string) {
    const field = fields.find((item) => item.name === name)
    if (!field) return
    condition.field = name
    if (!operatorsFor(field).includes(condition.op)) condition.op = operatorsFor(field)[0]
    condition.value = defaultValue(field, condition.op)
  }

  function changeOp(condition: FilterCondition, op: FilterOp) {
    const field = fieldOf(condition)
    const reset = op === 'null' || condition.op === 'null' || op === 'in' || condition.op === 'in'
    condition.op = op
    if (reset) condition.value = defaultValue(field, op)
  }

  function placeholder(condition: FilterCondition): string {
    const field = fieldOf(condition)
    if (condition.op === 'in') return `Comma-separated, up to ${MAX_IN_VALUES}`
    if (condition.op === 'like') return '%text%'
    if (field.type === 'json') return 'JSON value'
    return 'Value'
  }
</script>

<form
  class="card filter-builder"
  onsubmit={(event) => {
    event.preventDefault()
    onApply()
  }}
>
  {#each conditions as condition, index (condition.key)}
    <div class="condition">
      <select
        value={condition.field}
        aria-label={`Filter ${index + 1} field`}
        onchange={(event) => changeField(conditions[index], event.currentTarget.value)}
      >
        {#each fields as field (field.name)}
          <option value={field.name}>{field.name} ({field.type})</option>
        {/each}
      </select>
      <select
        value={condition.op}
        aria-label={`Filter ${index + 1} operator`}
        onchange={(event) => changeOp(conditions[index], event.currentTarget.value as FilterOp)}
      >
        {#each operatorsFor(fieldOf(condition)) as op (op)}
          <option value={op}>{OP_LABELS[op]}</option>
        {/each}
      </select>
      {#if condition.op === 'null'}
        <select bind:value={conditions[index].value} aria-label={`Filter ${index + 1} value`}>
          <option value="true">yes</option>
          <option value="false">no</option>
        </select>
      {:else if fieldOf(condition).type === 'bool' && condition.op !== 'in'}
        <select bind:value={conditions[index].value} aria-label={`Filter ${index + 1} value`}>
          <option value="true">true</option>
          <option value="false">false</option>
        </select>
      {:else if fieldOf(condition).type === 'date' && condition.op !== 'in'}
        <input
          type="datetime-local"
          step="1"
          value={condition.value}
          aria-label={`Filter ${index + 1} value`}
          oninput={(event) => (conditions[index].value = event.currentTarget.value)}
        />
      {:else}
        <input
          type="text"
          bind:value={conditions[index].value}
          maxlength={condition.op === 'like' ? MAX_LIKE_LENGTH : undefined}
          inputmode={['int', 'double'].includes(fieldOf(condition).type) && condition.op !== 'in' ? 'decimal' : 'text'}
          placeholder={placeholder(condition)}
          aria-label={`Filter ${index + 1} value`}
        />
      {/if}
      <IconBtn
        icon="close"
        label={`Remove filter ${index + 1}`}
        onclick={() => (conditions = conditions.filter((item) => item.key !== condition.key))}
      />
    </div>
  {/each}
  {#if conditions.some((condition) => condition.op === 'like')}
    <p class="hint-text">Use % for any text and _ for one character, with up to 8 wildcards.</p>
  {/if}
  {#if error}
    <p class="notice bad">{error}</p>
  {/if}
  <div class="dialog-actions">
    <button
      class="ghost add"
      type="button"
      disabled={fields.length === 0}
      onclick={() => (conditions = [...conditions, newCondition(fields[0])])}
    >
      + Condition
    </button>
    <button class="ghost" type="button" onclick={onClose}>Close</button>
    <button class="primary" type="submit">Apply filters</button>
  </div>
</form>

<style>
  .filter-builder {
    padding: 0.9rem;
    display: grid;
    gap: 0.6rem;
    max-width: 820px;
  }

  .condition {
    display: grid;
    grid-template-columns: minmax(0, 1fr) minmax(0, 10rem) minmax(0, 1.4fr) auto;
    gap: 0.45rem;
    align-items: center;
  }

  .condition input,
  .condition select {
    width: 100%;
    min-width: 0;
  }

  .add {
    margin-right: auto;
  }

  @media (max-width: 720px) {
    .condition {
      grid-template-columns: minmax(0, 1fr) auto;
    }
  }
</style>
