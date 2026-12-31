<script lang="ts">
  import {
    changeFieldType,
    isPasswordField,
    SELF_REF,
    supportsBounds,
    supportsDefault,
    supportsValidator,
    type FieldDraft,
  } from './fieldDraft'
  import {
    FIELD_TYPES,
    FK_POLICIES,
    INT_PRECISIONS,
    intRange,
    isTextType,
    isValidName,
    VALIDATORS,
    validatorFor,
    type SchemaField,
    type SchemaRecord,
  } from './types'

  let {
    field = $bindable(),
    schemas = [],
    showSqliteHint = false,
    nameRequired = true,
    optionsOnly = false,
    constraintsOnly = false,
    original = null,
    selfFields = null,
    selfName = '',
  }: {
    field: FieldDraft
    schemas?: SchemaRecord[]
    showSqliteHint?: boolean
    nameRequired?: boolean
    optionsOnly?: boolean
    constraintsOnly?: boolean
    original?: SchemaField | null
    selfFields?: { name: string; type: string }[] | null
    selfName?: string
  } = $props()

  const constraintChange = $derived(
    field.required || field.unique || Boolean(field.fkEntity) || Boolean(field.defaultValue),
  )
  const locked = $derived(isPasswordField(field))
  const nameInvalid = $derived(field.name.trim() !== '' && !isValidName(field.name.trim()))
  const renamed = $derived(Boolean(original && field.name.trim() !== original.name))
  const retyped = $derived(Boolean(original && field.type !== original.type))
  const lengthBound = $derived(isTextType(field.type))
  const range = $derived(field.type === 'int' ? intRange(field.precision) : null)
  const targets = $derived(schemas.filter((item) => item.schema.type !== 'view'))
  const fkFields = $derived.by(() => {
    const source: { name: string; type: string }[] =
      field.fkEntity === SELF_REF
        ? (selfFields ?? []).filter((item) => item.name !== field.name.trim())
        : (targets.find((item) => item.schema.name === field.fkEntity)?.schema.fields ?? [])
    const names = source.filter((item) => item.type === field.type).map((item) => item.name)
    if (field.fkField && !names.includes(field.fkField) && original?.foreign_key?.field === field.fkField) {
      names.unshift(field.fkField)
    }
    return names
  })

  function pickEntity(value: string) {
    field.fkEntity = value
    field.fkField = fkFields[0] ?? 'id'
  }
</script>

<div class="form-grid">
  {#if !optionsOnly && !constraintsOnly}
    <label class="stack-label">
      Name
      <input type="text" bind:value={field.name} required={nameRequired} maxlength="64" />
    </label>
    {#if nameInvalid}
      <p class="error-text hint-text">Use 1–64 letters, numbers, or underscores.</p>
    {/if}
    {#if renamed}
      <p class="notice">Renaming {original?.name} changes the column that clients and access rules refer to.</p>
    {/if}
    <label class="stack-label">
      Type
      <select value={field.type} onchange={(event) => changeFieldType(field, event.currentTarget.value)}>
        {#each FIELD_TYPES as item (item)}
          <option value={item}>{item}</option>
        {/each}
      </select>
    </label>
    {#if retyped}
      <p class="notice">
        Changing {original?.type} to {field.type} converts stored values. The server rejects changes that would narrow
        the column.
      </p>
    {/if}
  {/if}

  {#if !constraintsOnly}
    {#if field.type === 'int'}
      <label class="stack-label">
        Precision
        <select bind:value={field.precision}>
          {#each INT_PRECISIONS as item (item)}
            <option value={item}>{item}</option>
          {/each}
        </select>
        <span class="hint-text">Range {range?.min} to {range?.max}</span>
      </label>
    {/if}
    {#if field.type === 'file'}
      <label class="toggle-row">
        <span>Multiple files</span>
        <input class="switch" type="checkbox" bind:checked={field.multiple} />
      </label>
      <div class="form-row">
        {#if field.multiple}
          <label class="stack-label">
            Max files
            <input type="number" min="2" step="1" bind:value={field.maxSelect} />
          </label>
        {/if}
        <label class="stack-label">
          Max size (bytes)
          <input type="number" min="0" step="1" bind:value={field.maxSize} />
          <span class="hint-text">0 uses the global max file size.</span>
        </label>
      </div>
      <label class="stack-label">
        Allowed file types
        <input type="text" bind:value={field.mimeTypes} placeholder="image/png, image/jpeg, .pdf" />
        <span class="hint-text">Comma-separated MIME types or extensions. Leave empty to allow any type.</span>
      </label>
      <label class="toggle-row">
        <span>Protected <small class="hint-text">(signed-in users only)</small></span>
        <input class="switch" type="checkbox" bind:checked={field.protected} />
      </label>
    {/if}
    <div>
      <label class="toggle-row">
        <span>Required</span>
        <input class="switch" type="checkbox" bind:checked={field.required} />
      </label>
      <label class="toggle-row">
        <span>Unique</span>
        <input class="switch" type="checkbox" bind:checked={field.unique} />
      </label>
      <label class="toggle-row">
        <span>Hidden {#if locked}<small class="hint-text">(always on for passwords)</small>{/if}</span>
        {#if locked}
          <input class="switch" type="checkbox" checked disabled />
        {:else}
          <input class="switch" type="checkbox" bind:checked={field.hidden} />
        {/if}
      </label>
      <label class="toggle-row">
        <span>Writable</span>
        <input class="switch" type="checkbox" bind:checked={field.writable} />
      </label>
    </div>
  {/if}

  {#if supportsDefault(field.type)}
    <label class="stack-label">
      Default value
      {#if field.type === 'bool'}
        <select bind:value={field.defaultValue}>
          <option value="">none</option>
          <option value="true">true</option>
          <option value="false">false</option>
        </select>
      {:else if field.type === 'json'}
        <textarea rows="2" class="mono" bind:value={field.defaultValue} placeholder={'{}'}></textarea>
      {:else}
        <input
          type="text"
          inputmode={field.type === 'int' || field.type === 'double' ? 'decimal' : 'text'}
          bind:value={field.defaultValue}
          placeholder={field.type === 'date' ? 'YYYY-MM-DD HH:MM:SS' : 'none'}
        />
      {/if}
    </label>
  {/if}
  {#if supportsBounds(field.type)}
    <div class="form-row">
      <label class="stack-label">
        {lengthBound ? 'Min length' : 'Min value'}
        <input type="number" step={field.type === 'double' ? 'any' : '1'} bind:value={field.minValue} placeholder="none" />
      </label>
      <label class="stack-label">
        {lengthBound ? 'Max length' : 'Max value'}
        <input type="number" step={field.type === 'double' ? 'any' : '1'} bind:value={field.maxValue} placeholder="none" />
      </label>
    </div>
  {/if}
  {#if supportsValidator(field.type)}
    <label class="stack-label">
      Validator
      <select bind:value={field.validator}>
        <option value="">none</option>
        {#each Object.keys(VALIDATORS) as item (item)}
          <option value={item}>{item}</option>
        {/each}
        {#if field.validator && !VALIDATORS[field.validator]}
          <option value={field.validator}>{field.validator}</option>
        {/if}
      </select>
      {#if validatorFor(field.validator)}
        <span class="hint-text">{validatorFor(field.validator)?.hint}</span>
      {/if}
    </label>
  {/if}

  {#if !constraintsOnly}
    <label class="stack-label">
      Foreign key entity
      <select value={field.fkEntity} onchange={(event) => pickEntity(event.currentTarget.value)}>
        <option value="">none</option>
        {#if selfFields}
          <option value={SELF_REF}>{selfName || 'This entity'} (self)</option>
        {/if}
        {#each targets as item (item.id)}
          <option value={item.schema.name}>{item.schema.name}</option>
        {/each}
      </select>
    </label>
    {#if field.fkEntity}
      {#if fkFields.length === 0}
        <p class="notice bad">That entity has no {field.type} field to reference.</p>
      {:else}
        <label class="stack-label">
          Referenced field
          <select bind:value={field.fkField}>
            {#each fkFields as item (item)}
              <option value={item}>{item}</option>
            {/each}
          </select>
          <span class="hint-text">Only fields of type {field.type} can be referenced.</span>
        </label>
      {/if}
      <div class="form-row">
        <label class="stack-label">
          On delete
          <select bind:value={field.fkOnDelete}>
            {#each FK_POLICIES as policy (policy)}
              <option value={policy}>{policy}</option>
            {/each}
          </select>
        </label>
        <label class="stack-label">
          On update
          <select bind:value={field.fkOnUpdate}>
            {#each FK_POLICIES as policy (policy)}
              <option value={policy}>{policy}</option>
            {/each}
          </select>
        </label>
      </div>
    {/if}
    {#if showSqliteHint && constraintChange}
      <p class="hint-text">On SQLite, required, unique, default, and foreign key changes rebuild the table and return 400 if existing rows cannot satisfy the change.</p>
    {/if}
  {/if}
</div>
