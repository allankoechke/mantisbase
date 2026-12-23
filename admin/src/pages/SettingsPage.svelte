<script lang="ts">
  import { apiGet, apiPatch, apiPost, ApiError } from '../lib/api'

  type Smtp = {
    host: string
    port: number
    user: string
    password: string
    from: string
    tls: boolean
  }

  type Settings = {
    orgName: string
    siteDomain: string
    corsAllowedOrigins: string[]
    maxFileSize: number
    logRetentionDays: number
    databaseDebugLogs: boolean
    disableAdminRegistration: boolean
    disableSchemaMutations: boolean
    automigrate: boolean
    emailVerificationRequired: boolean
    sessionTimeout: number
    adminSessionTimeout: number
    jwtEnableSetIssuer: boolean
    jwtEnableSetAudience: boolean
    realtimeMaxSseConnections: number
    realtimeMaxWsConnections: number
    realtimeMaxTopicsPerSession: number
    realtimeMaxOutboundMessages: number
    realtimeMaxOutboundBytes: number
    realtimeMaxChannelNameLength: number
    realtimeMaxChannelPayloadBytes: number
    realtimeMaxChannels: number
    realtimeMaxChannelSubscribers: number
    smtp: Smtp
    mantisVersion?: string
  }

  let { section = 'general' }: { section?: string } = $props()

  let settings = $state<Settings | null>(null)
  let corsText = $state('')
  let error = $state('')
  let notice = $state('')
  let saving = $state(false)
  let testEmail = $state('')
  let testing = $state(false)

  async function load() {
    error = ''
    const data = await apiGet<Settings>('/api/v1/sys/settings/config')
    settings = {
      ...data,
      corsAllowedOrigins: data.corsAllowedOrigins ?? [],
      realtimeMaxSseConnections: data.realtimeMaxSseConnections ?? 1024,
      realtimeMaxWsConnections: data.realtimeMaxWsConnections ?? 1024,
      realtimeMaxTopicsPerSession: data.realtimeMaxTopicsPerSession ?? 50,
      realtimeMaxOutboundMessages: data.realtimeMaxOutboundMessages ?? 256,
      realtimeMaxOutboundBytes: data.realtimeMaxOutboundBytes ?? 1048576,
      realtimeMaxChannelNameLength: data.realtimeMaxChannelNameLength ?? 64,
      realtimeMaxChannelPayloadBytes: data.realtimeMaxChannelPayloadBytes ?? 65536,
      realtimeMaxChannels: data.realtimeMaxChannels ?? 256,
      realtimeMaxChannelSubscribers: data.realtimeMaxChannelSubscribers ?? 1024,
      smtp: {
        host: data.smtp?.host ?? '',
        port: data.smtp?.port ?? 587,
        user: data.smtp?.user ?? '',
        password: data.smtp?.password ?? '',
        from: data.smtp?.from ?? '',
        tls: data.smtp?.tls ?? true,
      },
    }
    corsText = (data.corsAllowedOrigins ?? []).join('\n')
  }

  $effect(() => {
    void load().catch((err) => {
      error = err instanceof ApiError ? err.message : 'Could not load settings.'
    })
  })

  async function save(event: Event) {
    event.preventDefault()
    if (!settings) return
    saving = true
    error = ''
    notice = ''
    try {
      const payload = {
        ...settings,
        corsAllowedOrigins: corsText
          .split('\n')
          .map((item) => item.trim())
          .filter(Boolean),
        smtp: {
          ...settings.smtp,
          password: settings.smtp.password === '' ? '********' : settings.smtp.password,
        },
      }
      const updated = await apiPatch<Settings>('/api/v1/sys/settings/config', payload)
      settings = { ...settings, ...updated, smtp: { ...settings.smtp, ...(updated.smtp ?? {}) } }
      corsText = (settings.corsAllowedOrigins ?? []).join('\n')
      notice = 'Settings saved.'
    } catch (err) {
      error = err instanceof ApiError ? err.message : 'Could not save settings.'
    } finally {
      saving = false
    }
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
      error = err instanceof ApiError ? err.message : 'SMTP test failed.'
    } finally {
      testing = false
    }
  }
</script>

<section class="sys-page">
  {#if error}
    <p class="error-text">{error}</p>
  {/if}
  {#if notice}
    <p class="muted">{notice}</p>
  {/if}

  {#if settings && section === 'smtp'}
    <form class="card pad form-grid" onsubmit={save}>
      <h3>SMTP</h3>
      <label class="stack-label">Host <input bind:value={settings.smtp.host} placeholder="smtp.example.com or mock" /></label>
      <label class="stack-label">Port <input type="number" bind:value={settings.smtp.port} /></label>
      <label class="stack-label">Username <input bind:value={settings.smtp.user} /></label>
      <label class="stack-label">Password <input type="password" bind:value={settings.smtp.password} /></label>
      <label class="stack-label">From <input type="email" bind:value={settings.smtp.from} /></label>
      <label class="toggle-row">
        <span>Use TLS</span>
        <input class="switch" type="checkbox" bind:checked={settings.smtp.tls} />
      </label>
      <p class="muted">Leave the password as ******** to keep the stored secret. An empty box also keeps it.</p>
      <button class="primary" type="submit" disabled={saving}>{saving ? 'Saving…' : 'Save SMTP'}</button>
    </form>

    <form class="card pad form-grid" onsubmit={testSmtp}>
      <h3>Send SMTP test</h3>
      <label class="stack-label">Recipient <input type="email" bind:value={testEmail} required /></label>
      <button class="primary" type="submit" disabled={testing}>{testing ? 'Sending…' : 'Send test'}</button>
    </form>
  {:else if settings}
    <form class="card pad form-grid" onsubmit={save}>
      <h3>General</h3>
      {#if settings.mantisVersion}
        <p class="muted">Server {settings.mantisVersion}</p>
      {/if}
      <label class="stack-label">Organization <input bind:value={settings.orgName} /></label>
      <label class="stack-label">Site domain <input bind:value={settings.siteDomain} /></label>
      <label class="stack-label">
        CORS origins, one per line
        <textarea rows="3" bind:value={corsText}></textarea>
      </label>
      <label class="stack-label">Max file size (bytes) <input type="number" bind:value={settings.maxFileSize} /></label>
      <label class="stack-label">Log retention days <input type="number" bind:value={settings.logRetentionDays} /></label>
      <label class="stack-label">Session timeout (seconds) <input type="number" bind:value={settings.sessionTimeout} /></label>
      <label class="stack-label">Admin session timeout (seconds) <input type="number" bind:value={settings.adminSessionTimeout} /></label>
      <label class="stack-label">Max SSE connections <input type="number" bind:value={settings.realtimeMaxSseConnections} /></label>
      <label class="stack-label">Max WebSocket connections <input type="number" bind:value={settings.realtimeMaxWsConnections} /></label>
      <label class="stack-label">Max topics per session <input type="number" bind:value={settings.realtimeMaxTopicsPerSession} /></label>
      <label class="stack-label">Max outbound messages <input type="number" bind:value={settings.realtimeMaxOutboundMessages} /></label>
      <label class="stack-label">Max outbound bytes <input type="number" bind:value={settings.realtimeMaxOutboundBytes} /></label>
      <label class="stack-label">Max channel name length <input type="number" bind:value={settings.realtimeMaxChannelNameLength} /></label>
      <label class="stack-label">Max channel payload bytes <input type="number" bind:value={settings.realtimeMaxChannelPayloadBytes} /></label>
      <label class="stack-label">Max channels <input type="number" bind:value={settings.realtimeMaxChannels} /></label>
      <label class="stack-label">Max channel subscribers <input type="number" bind:value={settings.realtimeMaxChannelSubscribers} /></label>
      <label class="toggle-row">
        <span>Store debug logs</span>
        <input class="switch" type="checkbox" bind:checked={settings.databaseDebugLogs} />
      </label>
      <label class="toggle-row">
        <span>Disable admin registration</span>
        <input class="switch" type="checkbox" bind:checked={settings.disableAdminRegistration} />
      </label>
      <label class="toggle-row">
        <span>Disable schema mutations</span>
        <input class="switch" type="checkbox" bind:checked={settings.disableSchemaMutations} />
      </label>
      <label class="toggle-row">
        <span>Automigrate</span>
        <input class="switch" type="checkbox" bind:checked={settings.automigrate} />
      </label>
      <label class="toggle-row">
        <span>Require email verification</span>
        <input class="switch" type="checkbox" bind:checked={settings.emailVerificationRequired} />
      </label>
      <label class="toggle-row">
        <span>JWT issuer from org name</span>
        <input class="switch" type="checkbox" bind:checked={settings.jwtEnableSetIssuer} />
      </label>
      <label class="toggle-row">
        <span>JWT audience from site domain</span>
        <input class="switch" type="checkbox" bind:checked={settings.jwtEnableSetAudience} />
      </label>
      <button class="primary" type="submit" disabled={saving}>{saving ? 'Saving…' : 'Save settings'}</button>
    </form>
  {/if}
</section>
