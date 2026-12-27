<script lang="ts">
  import { eventSummary, type LoggedEvent } from './realtime'

  let { events, empty = 'No events yet.' }: { events: LoggedEvent[]; empty?: string } = $props()
</script>

{#if events.length === 0}
  <p class="muted">{empty}</p>
{:else}
  <ul class="log">
    {#each events as event (event.id)}
      <li>
        <details>
          <summary>
            <span class="time mono">{event.at}</span>
            <span class={['badge', event.type === 'error' && 'bad', event.type === 'change' && 'ok']}>{event.type}</span>
            <span class="summary">{eventSummary(event)}</span>
          </summary>
          <pre class="code-block">{JSON.stringify(event.data, null, 2)}</pre>
        </details>
      </li>
    {/each}
  </ul>
{/if}

<style>
  .log {
    list-style: none;
    margin: 0;
    padding: 0;
    display: grid;
    gap: 0.35rem;
  }

  li {
    border: 1px solid var(--mb-border);
    border-radius: 8px;
    padding: 0.4rem 0.6rem;
    background: var(--mb-bg-elevated);
    min-width: 0;
  }

  summary {
    display: flex;
    align-items: center;
    gap: 0.5rem;
    cursor: pointer;
    font-size: 0.85rem;
  }

  .time {
    color: var(--mb-muted);
    flex: 0 0 auto;
  }

  .summary {
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    min-width: 0;
  }

  pre {
    margin-top: 0.5rem;
    max-height: 20rem;
    overflow: auto;
  }

  p {
    margin: 0;
  }
</style>
