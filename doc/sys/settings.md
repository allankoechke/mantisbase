---
title: Settings
description: Configure server settings, SMTP, and CORS.
group: ops
order: 340
label: Settings
---

Requires **admin authentication** for all settings endpoints.

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/sys/settings/config` | Get application settings |
| PATCH | `/api/v1/sys/settings/config` | Update application settings |
| POST | `/api/v1/sys/settings/smtp/test` | Send an SMTP test message |

PATCH returns **503** when `MB_DISABLE_CONFIG_MUTATIONS` is set to a truthy value. A successful PATCH reloads the CORS allowlist immediately (no server restart required).

The settings object contains the following fields:

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `orgName` | string | `"ACME Corp"` | Organization display name |
| `siteDomain` | string | `"https://acme.example.com"` | Public site URL (OAuth callbacks, JWT audience) |
| `corsAllowedOrigins` | array of strings | `["http://localhost:3000", "http://127.0.0.1:3000"]` | Browser origins allowed for cross-origin requests with credentials |
| `maxFileSize` | integer | `10485760` | Max file upload size in bytes (10 MiB). Uploads above this are rejected with **413** |
| `logRetentionDays` | integer | `5` | Delete application logs older than this many days (hourly cleanup job) |
| `databaseDebugLogs` | boolean | `false` | When **false**, `debug` and `trace` are console-only and are not inserted into `mb_logs`. `info`, `warn`, and `critical` are still stored. When **true**, `debug` and `trace` are stored as well. Database writes are queued on a background thread either way |
| `adminPalette` | string | `"mantis"` | Dashboard color palette. Allowed values: `mantis`, `ocean`, `gold`, `ember`, `slate` |
| `adminDarkMode` | boolean | `false` | When **false**, the admin dashboard uses the light theme. When **true**, it uses the dark theme |
| `disableAdminRegistration` | boolean | `false` | When **true**, blocks creating new admin accounts via the API (`POST /api/v1/sys/admins`, `POST /api/v1/sys/admins/setup`) with **503**. When false or unset, admin API registration is allowed. Does not affect `mantisbase admins --add`. |
| `disableSchemaMutations` | boolean | `false` | When **true**, blocks schema mutations via the API (`POST`, `PATCH`, `DELETE` on `/api/v1/schemas/*`) with **503**. `GET` remains available. Does not affect `mantisbase schema` CLI commands. |
| `automigrate` | boolean | on when debug/`--dev` is enabled | When **true**, each schema create, update, or drop writes the next numbered JS file in the migrations directory. GET returns the effective value after CLI flags and this setting. |
| `emailVerificationRequired` | boolean | `false` | Require email verification on registration |
| `sessionTimeout` | integer | `86400` | User session timeout in seconds (24 h) |
| `adminSessionTimeout` | integer | `3600` | Admin session timeout in seconds (1 h) |
| `jwtEnableSetIssuer` | boolean | `false` | Set JWT issuer from `orgName` |
| `jwtEnableSetAudience` | boolean | `false` | Set JWT audience from `siteDomain` |
| `realtimeMaxSseConnections` | integer | `1024` | Maximum concurrent SSE sessions. A new `GET /api/v1/realtime` returns **503** when the cap is reached |
| `realtimeMaxWsConnections` | integer | `1024` | Maximum concurrent WebSocket sessions. A new upgrade is closed with code 1008 when the cap is reached |
| `realtimeMaxTopicsPerSession` | integer | `50` | Maximum topics on one SSE or WebSocket session |
| `realtimeMaxOutboundMessages` | integer | `256` | Per-connection outbound queue length. A slow subscriber is disconnected when the queue is full |
| `realtimeMaxOutboundBytes` | integer | `1048576` | Per-connection outbound queue size in bytes |
| `realtimeMaxChannelNameLength` | integer | `64` | Maximum user-channel name length |
| `realtimeMaxChannelPayloadBytes` | integer | `65536` | Maximum JSON payload size for a channel publish |
| `realtimeMaxChannels` | integer | `256` | Maximum in-memory user channels |
| `realtimeMaxChannelSubscribers` | integer | `1024` | Maximum subscribers on one channel |
| `smtp` | object | see below | Outbound mail configuration |

## SMTP

SMTP credentials are stored in the `smtp` object of application settings. There is no SMTP environment variable. Any of these writes the same record and applies it to the mailer immediately (no restart):

1. **Admin dashboard** — sign in at `/mb`, open **Settings → SMTP** (`/mb/settings/smtp`), and fill in Host, Port, Username, Password, From Address, and Use TLS.
2. **REST** — `PATCH /api/v1/sys/settings/config` with an `smtp` object (admin authentication required).
3. **Startup script** — `app.settings().set("smtp", JSON.stringify({...}))`. See [Scripting](../scripting.md).

`MB_DISABLE_CONFIG_MUTATIONS` blocks the dashboard save and the PATCH endpoint (**503**). A script running inside the server can still call `app.settings().set`.

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `host` | string | `""` | SMTP server hostname. Empty host disables sending. `mock` and `localhost:0` capture messages in-process and do not connect (tests). |
| `port` | integer | `587` | SMTP port, 1–65535 |
| `user` | string | `""` | AUTH username. Leave empty to skip authentication |
| `password` | string | `""` | AUTH password |
| `from` | string | `""` | Envelope and header From address. Required, together with `host`, before the mailer will send |
| `tls` | boolean | `true` | Encrypt the session. See below |

TLS modes:

- `tls: true` and port **465** — implicit TLS
- `tls: true` and any other port (typically **587**) — STARTTLS. Authentication is refused if the server does not advertise STARTTLS
- `tls: false` — cleartext

Password handling is the same for PATCH and `app.settings().set`:

- **GET** and `app.settings().get("smtp")` / `configs()` return a non-empty password as `"********"`. An empty password stays `""`.
- Sending `"********"`, or omitting `password`, keeps the stored password.
- Sending `""` clears the stored password.
- Any other string replaces it.

The dashboard leaves the password box empty and only sends the SMTP fields you change. Leave the box empty to keep the current password, or type a new value to replace it. **Clear stored password** sends `"password": ""` to remove it. A password that is literally eight asterisks cannot be stored, because that string means "keep the current value".

Example (admin auth required):

```json
{
  "smtp": {
    "host": "smtp.example.com",
    "port": 587,
    "user": "mailer",
    "password": "s3cret",
    "from": "app@example.com",
    "tls": true
  }
}
```

## Test a saved SMTP configuration

`POST /api/v1/sys/settings/smtp/test` sends a message whose subject and body are `Hey, it works!` to the address in the body. Admin authentication is required. The call uses the SMTP settings already stored; it does not change them, and `MB_DISABLE_CONFIG_MUTATIONS` does not block it.

```json
{ "email": "you@example.com" }
```

Success:

```json
{
  "status": 200,
  "error": "",
  "data": {
    "to": "you@example.com",
    "subject": "MantisBase: Hey, it works!",
    "message": "If you are seeing this, the SMTP Settings are OK!"
  }
}
```

Failures use the same envelope, with `data` as `{}`:

| Status | When |
|--------|------|
| **400** | `email` is missing, not a string, or not an address. SMTP is not configured (`host` and `from` are required). |
| **401** | Missing or invalid admin credentials |
| **429** | That recipient already received 3 messages in the last hour |
| **502** | The SMTP server rejected the message or could not be reached |

The GET response also includes `mantisVersion` (the running server version).

## Cross-Origin Resource Sharing (CORS)

MantisBase enables credentialed cross-origin browser access when the request `Origin` header matches an entry in the allowlist. Allowed origins are loaded from:

1. **`corsAllowedOrigins`** in application settings (GET/PATCH `/api/v1/sys/settings/config`)
2. **`MB_CORS_ORIGINS`** environment variable — comma-separated list, merged with settings at server startup and after each settings PATCH

Example environment variable:

```bash
export MB_CORS_ORIGINS="http://localhost:3000,https://app.example.com"
```

Example settings PATCH (admin auth required):

```json
{
  "corsAllowedOrigins": [
    "http://localhost:3000",
    "https://app.example.com"
  ]
}
```

For credentialed requests (`fetch(..., { credentials: "include" })`), responses echo the exact matching origin and set `Access-Control-Allow-Credentials: true`. Wildcard `Access-Control-Allow-Origin: *` is not used.

`http://localhost:3000` and `http://127.0.0.1:3000` are different origins; list each host your frontend uses. Preflight `OPTIONS` requests are handled automatically for allowed origins.

See also [Docker configuration](../docker.md) for `MB_CORS_ORIGINS` in container deployments.
