<script lang="ts">
  import { onDestroy, tick, untrack } from 'svelte'
  import {
    checkExpr,
    completeExpr,
    highlightExpr,
    type Completion,
    type CompletionResult,
    type ExprCatalogEntry,
    type ExprDiagnostic,
    type ExprField,
    type ExprFix,
    type ExprSchema,
  } from './expr'

  let {
    value = $bindable(''),
    label,
    placeholder = '',
    record = false,
    fields = [],
    userFields = [],
    onValidity,
  }: {
    value?: string
    label: string
    placeholder?: string
    record?: boolean
    fields?: ExprField[]
    userFields?: ExprField[]
    onValidity?: (invalid: boolean) => void
  } = $props()

  const id = $props.id()

  let input: HTMLTextAreaElement
  let list = $state<HTMLUListElement>()
  let checked = $state<{ source: string; diagnostics: ExprDiagnostic[] }>({ source: '', diagnostics: [] })
  let catalog = $state.raw<ExprCatalogEntry[]>([])
  let schema = $state.raw<Record<string, ExprSchema>>({})
  let failed = $state(false)
  let completion = $state.raw<CompletionResult | null>(null)
  let active = $state(0)

  const source = $derived(value ?? '')
  const fresh = $derived(checked.source === source)
  const diagnostics = $derived(fresh ? checked.diagnostics : [])
  const segments = $derived(highlightExpr(source, diagnostics))
  const invalid = $derived(diagnostics.some((d) => d.severity === 'error'))
  const contextKey = $derived(JSON.stringify({ record, fields, userFields }))

  $effect(() => {
    const expr = source
    const context = JSON.parse(contextKey)
    const controller = new AbortController()
    const delay = untrack(() => (catalog.length ? 300 : 0))
    const timer = setTimeout(() => {
      checkExpr(expr, context, controller.signal)
        .then((result) => {
          checked = { source: expr, diagnostics: result.diagnostics }
          catalog = result.catalog
          schema = result.schema
          failed = false
        })
        .catch(() => {
          if (controller.signal.aborted) return
          checked = { source: expr, diagnostics: [] }
          failed = true
        })
    }, delay)
    return () => {
      clearTimeout(timer)
      controller.abort()
    }
  })

  $effect(() => {
    const state = invalid
    untrack(() => onValidity?.(state))
  })

  onDestroy(() => onValidity?.(false))

  function close() {
    completion = null
  }

  function suggest(force = false) {
    if (!input || input.selectionStart !== input.selectionEnd) return close()
    completion = completeExpr(input.value, input.selectionStart, schema, catalog, force)
    active = 0
  }

  function onInput(event: Event) {
    value = input.value
    const type = (event as InputEvent).inputType ?? ''
    if (type.startsWith('delete')) {
      if (completion) suggest()
    } else if (type === 'insertText' || type === 'insertCompositionText') {
      suggest()
    } else {
      close()
    }
  }

  async function replace(start: number, end: number, text: string, caret = 0) {
    input.focus()
    input.setSelectionRange(start, end)
    // execCommand keeps the browser's undo history.
    if (!document.execCommand('insertText', false, text)) {
      input.setRangeText(text, start, end, 'end')
      value = input.value
    }
    close()
    await tick()
    const at = start + text.length + caret
    input.setSelectionRange(at, at)
  }

  function accept(item: Completion) {
    if (!completion) return
    const { start, end } = completion
    const hasCall = source[end] === '(' && (item.kind === 'method' || item.kind === 'function')
    void replace(start, end, hasCall ? item.label : item.insert, hasCall ? 0 : item.caret)
  }

  function applyFix(fix: ExprFix) {
    void replace(fix.start, fix.end, fix.replacement)
  }

  function reveal(d: ExprDiagnostic) {
    input.focus()
    input.setSelectionRange(d.start, d.end)
  }

  function move(step: number) {
    if (!completion) return
    const count = completion.items.length
    active = (active + step + count) % count
    void tick().then(() => list?.querySelector('[aria-selected="true"]')?.scrollIntoView({ block: 'nearest' }))
  }

  function onKeydown(event: KeyboardEvent) {
    if (event.key === ' ' && event.ctrlKey) {
      event.preventDefault()
      suggest(true)
      return
    }
    if (!completion) return
    if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
      event.preventDefault()
      move(event.key === 'ArrowDown' ? 1 : -1)
    } else if ((event.key === 'Enter' || event.key === 'Tab') && !event.shiftKey && !event.isComposing) {
      event.preventDefault()
      accept(completion.items[active])
    } else if (event.key === 'Escape') {
      event.preventDefault()
      event.stopPropagation()
      close()
    } else if (['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(event.key)) {
      close()
    }
  }
</script>

<div class="expr">
  <div class={['expr-box', invalid && 'invalid']}>
    <pre class="expr-layer expr-backdrop" aria-hidden="true">{#each segments as segment, i (i)}<span
          class={[segment.kind && `mbs-${segment.kind}`, segment.severity && `mark-${segment.severity}`]}
          >{segment.text}</span
        >{/each}{'\u200b'}</pre>
    <textarea
      bind:this={input}
      class="expr-layer expr-input"
      rows="2"
      value={source}
      {placeholder}
      aria-label={label}
      aria-invalid={invalid}
      aria-describedby={diagnostics.length ? `${id}-diagnostics` : undefined}
      aria-autocomplete="list"
      aria-controls={completion ? `${id}-completion` : undefined}
      aria-activedescendant={completion ? `${id}-option-${active}` : undefined}
      spellcheck="false"
      autocomplete="off"
      autocapitalize="off"
      oninput={onInput}
      onkeydown={onKeydown}
      onclick={close}
      onblur={close}
    ></textarea>
    {#if completion}
      <div class="completion">
        <ul bind:this={list} id={`${id}-completion`} role="listbox" aria-label="Suggestions">
          {#each completion.items as item, i (`${item.kind}:${item.label}`)}
            <li
              id={`${id}-option-${i}`}
              role="option"
              aria-selected={i === active}
              onmousedown={(event) => {
                event.preventDefault()
                accept(item)
              }}
              onmousemove={() => (active = i)}
            >
              <span class={`mbs-${item.kind}`}>{item.label}</span>
              <span class="detail">{item.detail}</span>
            </li>
          {/each}
        </ul>
        {#if completion.items[active]?.doc}
          <p class="doc">{completion.items[active].doc}</p>
        {/if}
      </div>
    {/if}
  </div>

  {#if diagnostics.length}
    <ul class="diagnostics" id={`${id}-diagnostics`} aria-live="polite">
      {#each diagnostics as d, i (i)}
        <li class={d.severity}>
          <button type="button" class="message" onclick={() => reveal(d)}>
            <span class="severity">{d.severity}</span>
            {d.message}
            <span class="where">{d.line}:{d.column}</span>
          </button>
          {#if d.fix}
            <button type="button" class="fix" onclick={() => d.fix && applyFix(d.fix)}>{d.fix.title}</button>
          {/if}
        </li>
      {/each}
    </ul>
  {:else if failed}
    <p class="hint-text">Live checks are unavailable. The expression will be checked when you save.</p>
  {/if}
</div>

<style>
  .expr {
    display: grid;
    gap: 0.35rem;
    min-width: 0;
  }

  .expr-box {
    position: relative;
    display: grid;
    min-width: 0;
    border: 1px solid var(--mb-border);
    border-radius: 8px;
    background: var(--mb-bg);
  }

  .expr-box.invalid {
    border-color: color-mix(in srgb, var(--mb-danger) 60%, var(--mb-border));
  }

  .expr-box:focus-within {
    outline: 2px solid var(--mb-accent);
    outline-offset: 1px;
  }

  .expr-layer {
    grid-area: 1 / 1;
    box-sizing: border-box;
    width: 100%;
    min-width: 0;
    margin: 0;
    padding: 0.5rem 0.7rem;
    border: 0;
    border-radius: 7px;
    font-family: var(--mb-mono);
    font-size: 0.85rem;
    font-weight: 400;
    font-style: normal;
    line-height: 1.5;
    letter-spacing: normal;
    word-spacing: normal;
    font-variant-ligatures: none;
    tab-size: 4;
    text-align: left;
    white-space: pre-wrap;
    overflow-wrap: break-word;
    word-break: normal;
  }

  .expr-backdrop {
    min-height: calc(3em + 1rem);
    color: var(--mb-fg);
    pointer-events: none;
  }

  .expr-input {
    height: 100%;
    resize: none;
    overflow: hidden;
    background: transparent;
    color: transparent;
    caret-color: var(--mb-fg);
    outline: none;
  }

  .expr-input::placeholder {
    color: var(--mb-muted);
    opacity: 0.8;
  }

  .expr-input::selection {
    background: color-mix(in srgb, var(--mb-accent) 30%, transparent);
    color: transparent;
  }

  .mark-error,
  .mark-warning,
  .mark-hint {
    text-decoration: underline wavy;
    text-underline-offset: 3px;
    text-decoration-skip-ink: none;
  }

  .mark-error {
    text-decoration-color: var(--mb-danger);
  }

  .mark-warning {
    text-decoration-color: var(--mbs-warning);
  }

  .mark-hint {
    text-decoration-style: dotted;
    text-decoration-color: var(--mb-muted);
  }

  .completion {
    position: absolute;
    z-index: 20;
    top: calc(100% + 4px);
    left: 0;
    width: min(26rem, 100%);
    border: 1px solid var(--mb-border);
    border-radius: 8px;
    background: var(--mb-bg-elevated);
    box-shadow: var(--mb-shadow);
    overflow: hidden;
  }

  .completion ul {
    margin: 0;
    padding: 0.2rem;
    list-style: none;
    max-height: 12rem;
    overflow-y: auto;
  }

  .completion li {
    display: flex;
    justify-content: space-between;
    gap: 0.8rem;
    padding: 0.2rem 0.5rem;
    border-radius: 5px;
    font-family: var(--mb-mono);
    font-size: 0.8rem;
    cursor: pointer;
  }

  .completion li[aria-selected='true'] {
    background: color-mix(in srgb, var(--mb-accent) 18%, transparent);
  }

  .detail {
    color: var(--mb-muted);
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }

  .doc {
    margin: 0;
    padding: 0.35rem 0.7rem;
    border-top: 1px solid var(--mb-border);
    color: var(--mb-muted);
    font-size: 0.78rem;
  }

  .diagnostics {
    display: grid;
    gap: 0.25rem;
    margin: 0;
    padding: 0;
    list-style: none;
    font-size: 0.8rem;
  }

  .diagnostics li {
    display: flex;
    flex-wrap: wrap;
    align-items: baseline;
    gap: 0.4rem;
    color: var(--mb-muted);
  }

  .diagnostics li.error {
    color: var(--mb-danger);
  }

  .diagnostics li.warning {
    color: var(--mbs-warning);
  }

  .message {
    padding: 0;
    border: 0;
    background: none;
    color: inherit;
    text-align: left;
    cursor: pointer;
  }

  .severity {
    font-weight: 600;
    text-transform: capitalize;
  }

  .where {
    color: var(--mb-muted);
    font-family: var(--mb-mono);
    font-size: 0.72rem;
  }

  .fix {
    padding: 0 0.45rem;
    border: 1px solid var(--mb-border);
    border-radius: 999px;
    background: var(--mb-bg-elevated);
    color: var(--mb-fg);
    font-size: 0.75rem;
    cursor: pointer;
  }

  .fix:hover {
    border-color: var(--mb-accent);
  }
</style>
