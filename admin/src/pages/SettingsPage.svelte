<script lang="ts">
  import { onMount } from 'svelte'
  import { apiPost, errorMessage } from '../lib/api'
  import { confirmAction } from '../lib/confirm.svelte'
  import { formatBytes, formatDuration } from '../lib/records'
  import { loadSettings, patchSettings, type Settings, type SmtpSettings } from '../lib/schemas.svelte'

  let { section = 'general' }: { section?: string } = $props()

  type NumberKey = {
    [K in keyof Settings]-?: Settings[K] extends number ? K : never
  }[keyof Settings]
  type BoolKey = {
    [K in keyof Settings]-?: Settings[K] extends boolean ? K : never
  }[keyof Settings]
  type NumberField = { key: NumberKey; label: string; unit?: 'bytes' | 'seconds' | 'days'; hint?: string }
  type BoolField = { key: BoolKey; label: string; hint?: string }

  const generalNumbers: NumberField[] = [{ key: 'logRetentionDays', label: 'Log retention', unit: 'days' }]
  const generalFlags: BoolField[] = [
    { key: 'automigrate', label: 'Automigrate', hint: 'Record schema changes as migration files.' },
    { key: 'databaseDebugLogs', label: 'Store debug logs' },
  ]
  const securityNumbers: NumberField[] = [
    { key: 'sessionTimeout', label: 'User session timeout', unit: 'seconds' },
    { key: 'adminSessionTimeout', label: 'Admin session timeout', unit: 'seconds' },
  ]
  const securityFlags: BoolField[] = [
    { key: 'disableAdminRegistration', label: 'Disable admin registration' },
    { key: 'disableSchemaMutations', label: 'Disable schema mutations' },
    { key: 'emailVerificationRequired', label: 'Require email verification' },
    { key: 'jwtEnableSetIssuer', label: 'JWT issuer from org name' },
    { key: 'jwtEnableSetAudience', label: 'JWT audience from site domain' },
  ]
  const fileNumbers: NumberField[] = [
    { key: 'maxFileSize', label: 'Max file size', unit: 'bytes', hint: 'Applies to uploads unless a field sets its own limit.' },
  ]
  const realtimeNumbers: NumberField[] = [
    { key: 'realtimeMaxSseConnections', label: 'Max SSE connections' },
    { key: 'realtimeMaxWsConnections', label: 'Max WebSocket connections' },
    { key: 'realtimeMaxTopicsPerSession', label: 'Max topics per session' },
    { key: 'realtimeMaxOutboundMessages', label: 'Max outbound messages' },
    { key: 'realtimeMaxOutboundBytes', label: 'Max outbound buffer', unit: 'bytes' },
    { key: 'realtimeMaxChannels', label: 'Max channels' },
    { key: 'realtimeMaxChannelSubscribers', label: 'Max channel subscribers' },
    { key: 'realtimeMaxChannelNameLength', label: 'Max channel name length' },
    { key: 'realtimeMaxChannelPayloadBytes', label: 'Max channel payload', unit: 'bytes' },
  ]
  const allNumbers = [...generalNumbers, ...securityNumbers, ...fileNumbers, ...realtimeNumbers]

  let settings = $state<Settings | null>(null)
  let original = $state<Settings | null>(null)
  let corsText = $state('')
  let smtpPassword = $state('')
  let error = $state('')
  let notice = $state('')
  let saving = $state(false)
  let testEmail = $state('')
  let testing = $state(false)

  const corsList = $derived(
    corsText
      .split('\n')
      .map((item) => item.trim())
      .filter(Boolean),
  )

  const changes = $derived.by(() => {
    const body: Record<string, unknown> = {}
    if (!settings || !original) return body
    if (section === 'smtp') {
      const smtp: Partial<SmtpSettings> = {}
      for (const key of ['host', 'port', 'user', 'from', 'tls'] as const) {
        if (settings.smtp[key] !== original.smtp[key]) Object.assign(smtp, { [key]: settings.smtp[key] })
      }
      if (smtpPassword) smtp.password = smtpPassword
      if (Object.keys(smtp).length > 0) body.smtp = smtp
      return body
    }
    for (const key of Object.keys(settings) as (keyof Settings)[]) {
      if (key === 'smtp' || key === 'mantisVersion' || key === 'corsAllowedOrigins') continue
      if (settings[key] !== original[key]) body[key] = settings[key]
    }
    if (JSON.stringify(corsList) !== JSON.stringify(original.corsAllowedOrigins)) body.corsAllowedOrigins = corsList
    return body
  })
  const dirty = $derived(Object.keys(changes).length > 0)

  function normalize(data: Settings): Settings {
    const copy = JSON.parse(JSON.stringify(data)) as Settings
    return {
      ...copy,
      corsAllowedOrigins: copy.corsAllowedOrigins ?? [],
      realtimeMaxSseConnections: copy.realtimeMaxSseConnections ?? 1024,
      realtimeMaxWsConnections: copy.realtimeMaxWsConnections ?? 1024,
      realtimeMaxTopicsPerSession: copy.realtimeMaxTopicsPerSession ?? 50,
      realtimeMaxOutboundMessages: copy.realtimeMaxOutboundMessages ?? 256,
      realtimeMaxOutboundBytes: copy.realtimeMaxOutboundBytes ?? 1048576,
      realtimeMaxChannelNameLength: copy.realtimeMaxChannelNameLength ?? 64,
      realtimeMaxChannelPayloadBytes: copy.realtimeMaxChannelPayloadBytes ?? 65536,
      realtimeMaxChannels: copy.realtimeMaxChannels ?? 256,
      realtimeMaxChannelSubscribers: copy.realtimeMaxChannelSubscribers ?? 1024,
      smtp: {
        host: copy.smtp?.host ?? '',
        port: copy.smtp?.port ?? 587,
        user: copy.smtp?.user ?? '',
        password: copy.smtp?.password ?? '',
        from: copy.smtp?.from ?? '',
        tls: copy.smtp?.tls ?? true,
      },
    }
  }

  function apply(data: Settings) {
    original = normalize(data)
    settings = normalize(data)
    corsText = original.corsAllowedOrigins.join('\n')
    smtpPassword = ''
  }

  onMount(() => {
    loadSettings(true)
      .then(apply)
      .catch((err) => {
        error = errorMessage(err, 'Could not load settings.')
      })
  })

  function isPositiveInt(value: unknown): boolean {
    return typeof value === 'number' && Number.isInteger(value) && value > 0
  }

  function validate(body: Record<string, unknown>): string {
    for (const field of allNumbers) {
      if (field.key in body && !isPositiveInt(body[field.key])) return `${field.label} must be a positive whole number.`
    }
    const smtp = body.smtp as Partial<SmtpSettings> | undefined
    if (smtp && 'port' in smtp && (!isPositiveInt(smtp.port) || (smtp.port ?? 0) > 65535)) {
      return 'SMTP port must be a whole number from 1 to 65535.'
    }
    if (smtp?.password === '********') return 'The SMTP password cannot be eight asterisks.'
    return ''
  }

  async function persist(body: Record<string, unknown>, message: string) {
    saving = true
    error = ''
    notice = ''
    try {
      apply(await patchSettings(body))
      notice = message
    } catch (err) {
      error = errorMessage(err, 'Could not save settings.')
    } finally {
      saving = false
    }
  }

  async function save(event: Event) {
    event.preventDefault()
    if (!settings || !dirty) return
    const body = $state.snapshot(changes) as Record<string, unknown>
    error = validate(body)
    notice = ''
    if (error) return
    await persist(body, 'Settings saved.')
  }

  async function clearPassword() {
    const ok = await confirmAction('The stored SMTP password will be removed.', {
      title: 'Clear SMTP password?',
      confirmLabel: 'Clear',
    })
    if (!ok) return
    await persist({ smtp: { password: '' } }, 'SMTP password cleared.')
  }

  function discard() {
    if (original) apply(original)
    error = ''
    notice = ''
  }

  async function testSmtp(event: Event) {
    event.preventDefault()
    testing = true
    error = ''
    notice = ''
    try {
      const result = await apiPost<{ message?: string }>('/api/v1/sys/settings/smtp/test', {
        email: testEmail,
      })
      notice = result.message || 'SMTP test sent.'
    } catch (err) {
      error = errorMessage(err, 'SMTP test failed.')
    } finally {
      testing = false
    }
  }

  function unitText(field: NumberField, value: number): string {
    if (!isPositiveInt(value)) return ''
    if (field.unit === 'bytes') return formatBytes(value)
    if (field.unit === 'seconds') return formatDuration(value)
    if (field.unit === 'days') return value === 1 ? '1 day' : `${value} days`
    return ''
  }
</script>

{#snippet numberInput(field: NumberField)}
  {#if settings}
    <label class="stack-label">
      <span>
        {field.label}{field.unit ? ` (${field.unit})` : ''}
        {#if unitText(field, settings[field.key])}<span class="unit">{unitText(field, settings[field.key])}</span>{/if}
      </span>
      <input type="number" min="1" step="1" bind:value={settings[field.key]} />
      {#if field.hint}<span class="hint-text">{field.hint}</span>{/if}
    </label>
  {/if}
{/snippet}

{#snippet flagInput(field: BoolField)}
  {#if settings}
    <label class="toggle-row">
      <span>
        {field.label}
        {#if field.hint}<span class="hint-text flag-hint">{field.hint}</span>{/if}
      </span>
      <input class="switch" type="checkbox" bind:checked={settings[field.key]} />
    </label>
  {/if}
{/snippet}

{#snippet actions(label: string)}
  {#if error}<p class="notice bad">{error}</p>{/if}
  {#if notice}<p class="notice">{notice}</p>{/if}
  <div class="dialog-actions">
    <button class="ghost" type="button" disabled={!dirty || saving} onclick={discard}>Discard</button>
    <button class="primary" type="submit" disabled={saving || !dirty}>{saving ? 'Saving…' : label}</button>
  </div>
{/snippet}

<section class="sys-page">
  {#if !settings}
    {#if error}<p class="notice bad">{error}</p>{:else}<p class="muted">Loading settings…</p>{/if}
  {:else if section === 'smtp'}
    <form class="card pad form-grid" onsubmit={save} novalidate>
      <h3>SMTP</h3>
      <label class="stack-label">Host <input bind:value={settings.smtp.host} placeholder="smtp.example.com or mock" /></label>
      <label class="stack-label">Port <input type="number" min="1" max="65535" step="1" bind:value={settings.smtp.port} /></label>
      <label class="stack-label">Username <input bind:value={settings.smtp.user} autocomplete="off" /></label>
      <div class="stack-label">
        <label class="stack-label">
          Password
          <input
            type="password"
            autocomplete="new-password"
            bind:value={smtpPassword}
            placeholder={original?.smtp.password ? 'Stored. Leave blank to keep it.' : 'No password stored'}
          />
        </label>
        {#if original?.smtp.password}
          <div>
            <button class="ghost" type="button" disabled={saving} onclick={clearPassword}>Clear stored password</button>
          </div>
        {/if}
      </div>
      <label class="stack-label">From <input type="email" bind:value={settings.smtp.from} /></label>
      <label class="toggle-row">
        <span>Use TLS</span>
        <input class="switch" type="checkbox" bind:checked={settings.smtp.tls} />
      </label>
      {@render actions('Save SMTP')}
    </form>

    <form class="card pad form-grid" onsubmit={testSmtp}>
      <h3>Send SMTP test</h3>
      <label class="stack-label">Recipient <input type="email" bind:value={testEmail} required /></label>
      {#if dirty}<p class="hint-text">Save your SMTP changes before sending a test.</p>{/if}
      <div class="dialog-actions">
        <button class="primary" type="submit" disabled={testing || dirty}>{testing ? 'Sending…' : 'Send test'}</button>
      </div>
    </form>
  {:else}
    <form class="groups" onsubmit={save} novalidate>
      <div class="card pad form-grid">
        <h3>General</h3>
        {#if settings.mantisVersion}
          <p class="hint-text">Server {settings.mantisVersion}</p>
        {/if}
        <div class="pair">
          <label class="stack-label">Organization <input bind:value={settings.orgName} /></label>
          <label class="stack-label">Site domain <input bind:value={settings.siteDomain} placeholder="https://example.com" /></label>
        </div>
        {@render numberInput(generalNumbers[0])}
        {#each generalFlags as field (field.key)}{@render flagInput(field)}{/each}
      </div>

      <div class="card pad form-grid">
        <h3>Security</h3>
        <div class="pair">
          {#each securityNumbers as field (field.key)}{@render numberInput(field)}{/each}
        </div>
        <label class="stack-label">
          CORS origins, one per line
          <textarea class="mono" rows="3" bind:value={corsText}></textarea>
        </label>
        {#each securityFlags as field (field.key)}{@render flagInput(field)}{/each}
      </div>

      <div class="card pad form-grid">
        <h3>Files</h3>
        {#each fileNumbers as field (field.key)}{@render numberInput(field)}{/each}
      </div>

      <div class="card pad form-grid">
        <h3>Realtime</h3>
        <div class="pair">
          {#each realtimeNumbers as field (field.key)}{@render numberInput(field)}{/each}
        </div>
      </div>

      <div class="save-bar card pad form-grid">
        {@render actions('Save settings')}
      </div>
    </form>
  {/if}
</section>

<style>
  .groups {
    display: grid;
    gap: 1rem;
  }

  .pair {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(220px, 1fr));
    gap: 0.75rem;
    align-items: start;
  }

  .unit {
    color: var(--mb-muted);
    font-weight: 400;
    margin-left: 0.35rem;
  }

  .flag-hint {
    display: block;
  }

  .save-bar {
    position: sticky;
    bottom: 0;
    z-index: 2;
  }

  h3 {
    margin: 0;
  }
</style>
