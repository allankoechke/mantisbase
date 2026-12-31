---
title: System API
description: Admin endpoints for running and managing a MantisBase server.
group: ops
order: 330
label: System API
---

Health, metrics, backups, logs, admins, settings, SMTP, CORS, and self-update.

## System Endpoints

Most system endpoints are grouped under `/api/v1/sys/`. The health check is at `/api/v1/health`.

### Health Check

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/health` | Readiness: database `SELECT 1` + writable data directory |

Returns `200` with `{"status":"OK"}` when ready, or `503` with `{"status":"unavailable","reason":"database"|"disk"}` when not. See [Healthcheck](healthcheck.md) for details.

### Metrics

`GET /api/v1/metrics` returns Prometheus text (`text/plain; version=0.0.4; charset=utf-8`). The route answers **404** until metrics are turned on with `mantisbase serve --metrics` or `MB_METRICS=1`.

A request from a loopback address (`127.0.0.1`, `::1`) is served without a token. Any other peer needs an admin token: missing auth is **401**, a non-admin token is **403**. The peer address is the TCP connection, so `X-Forwarded-For` does not make a remote client look local.

The scrape reads counters kept in the process. It does not open a database session. `mantisbase_change_log_rows` is refreshed by the realtime worker on its read-only connection.

| Metric | Kind | Meaning |
|--------|------|---------|
| `mantisbase_sse_connections` | gauge | Open Server-Sent Events connections (see `realtimeMaxSseConnections`) |
| `mantisbase_inflight_requests` | gauge | Requests currently inside the router |
| `mantisbase_pool_checkout_wait_seconds` | counter | Time spent leasing a pooled database connection |
| `mantisbase_pool_checkouts` | counter | Pool leases taken through `Database::session()` |
| `mantisbase_pool_size` | gauge | Configured pool size |
| `mantisbase_change_log_rows` | gauge | Rows in `mb_change_log`, sampled by the realtime worker |
| `mantisbase_bcrypt_seconds` | counter | Time spent in bcrypt hash or verify |
| `mantisbase_access_rule_seconds` | counter | Time spent evaluating access rules |
| `mantisbase_database_info` | gauge | `1`, labeled with the active database `type` |
| `mantisbase_http_requests_total` | counter | Completed requests, labeled `method`, `status`, and `route` |
| `mantisbase_http_request_duration_seconds` | histogram | Request duration in seconds, labeled `method` and `route` |

`route` is the registered pattern, such as `/api/v1/entities/:entity_name/:id`, never the raw path. `status` is the HTTP status that was sent. Histogram buckets run from 1 ms to 10 s. The metrics scrape itself is not recorded, so polling does not fill the series.

```bash
MB_METRICS=1 mantisbase serve
curl -s http://127.0.0.1:7070/api/v1/metrics
```

### Backups

Requires **admin authentication**. A caller who is not signed in receives **401**. A signed-in user who is not an admin receives **403**.

| Method | Endpoint | Description |
|--------|----------|-------------|
| POST | `/api/v1/sys/backups` | Create a consistent snapshot archive |
| GET | `/api/v1/sys/backups` | List backup jobs started by this process |
| GET | `/api/v1/sys/backups/:id` | Fetch one backup job |

POST copies the SQLite database with the online backup API (a consistent snapshot, not a raw copy of the WAL), then stores that database and the `files/` tree in a zip archive under `<dataDir>/backups/<id>.zip`.

```json
{
  "include_files": true,
  "include_logs": false,
  "background": false
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `include_files` | boolean | `true` | Store uploaded files under `files/` |
| `include_logs` | boolean | `false` | Include `mantis_logs.db` |
| `background` | boolean | `false` | Run on a background thread and return immediately |

Archives whose estimated size is above 64 MiB are always started in the background, so the request thread is not held for a large file tree. Set `MB_BACKUP_SYNC_LIMIT_BYTES` to change that threshold. Passing `"background": false` when the estimate is over the limit returns **413**. A second backup while one is running returns **409**.

A finished job returns **201**. A background job returns **202** with `"state": "running"`. Poll `GET /api/v1/sys/backups/:id` until `state` is `completed` or `failed`.

```bash
curl -X POST http://localhost:7070/api/v1/sys/backups \
  -H "Authorization: Bearer <admin-token>" \
  -H "Content-Type: application/json" \
  -d '{"include_files": true}'
```

The response `data.path` is the archive on the server. Restore is offline: stop the process, extract the zip into an empty data directory, and start again. Remove any leftover `mantis.db-wal` and `mantis.db-shm` from the previous database so SQLite does not replay them onto the snapshot. See [Command Line Usage](cmd.md#backup).

Online backup is implemented for SQLite. Other engines return **400**.

### Updates

Requires **admin authentication**. A caller who is not signed in receives **401**. A signed-in user who is not an admin receives **403**.

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/sys/update` | Compare the running version with the latest GitHub release |
| POST | `/api/v1/sys/update` | Download that release and replace the running binary |

GET accepts `?pre=1` to include GitHub pre-releases. The `data` object includes `current_version`, `latest_tag`, `update_available`, `asset_name`, and `download_url`.

POST accepts an optional JSON body:

```json
{
  "pre": false,
  "force": false
}
```

When `update_available` is false and `force` is false, POST returns the check and leaves the binary unchanged. A successful replace sets `applied` and `restart_required` to true. Restart the process to run the new version.

Docker deployments should pull a newer image. POST returns **400** when the process is running in Docker. See [Command Line Usage](cmd.md#update).

```bash
curl http://localhost:7070/api/v1/sys/update \
  -H "Authorization: Bearer <admin-token>"
```

### Settings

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

#### SMTP

SMTP credentials are stored in the `smtp` object of application settings. There is no SMTP environment variable. Any of these writes the same record and applies it to the mailer immediately (no restart):

1. **Admin dashboard** — sign in at `/mb`, open **Settings → SMTP** (`/mb/settings/smtp`), and fill in Host, Port, Username, Password, From Address, and Use TLS.
2. **REST** — `PATCH /api/v1/sys/settings/config` with an `smtp` object (admin authentication required).
3. **Startup script** — `app.settings().set("smtp", JSON.stringify({...}))`. See [Scripting](scripting.md).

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

#### Test a saved SMTP configuration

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

#### Cross-Origin Resource Sharing (CORS)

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

See also [Docker configuration](docker.md) for `MB_CORS_ORIGINS` in container deployments.

### Admin Accounts

Admin account CRUD and authentication live under `/api/v1/sys/admins/`.

| Method | Endpoint | Description |
|--------|----------|-------------|
| POST | `/api/v1/sys/admins/login` | Admin login |
| POST | `/api/v1/sys/admins/refresh` | Refresh admin token |
| POST | `/api/v1/sys/admins/logout` | Admin logout |
| POST | `/api/v1/sys/admins/setup` | Create initial admin (first boot only) |
| GET | `/api/v1/sys/admins` | List admin accounts |
| GET | `/api/v1/sys/admins/:id` | Get admin account |
| POST | `/api/v1/sys/admins` | Create admin account |
| PATCH | `/api/v1/sys/admins/:id` | Update admin account |
| DELETE | `/api/v1/sys/admins/:id` | Delete admin account |

### Logs Endpoint

The logs endpoint provides access to system logs with filtering and cursor pagination. **Requires admin authentication.** Results are ordered by log `id` (descending).

`info`, `warn`, and `critical` are written to `mb_logs`. `debug` and `trace` go to the console unless `databaseDebugLogs` is **true** (see [Settings](#settings)). Every database write is queued: the request thread does not wait on `mantis_logs.db`. `GET` waits for that queue to drain, so a line issued before the call is included. `search` is a `LIKE` scan over `message` and `details`; `message` is not indexed.

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/sys/logs` | Get system logs with filtering and pagination |

#### Query Parameters

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `limit` | integer | `50` | Number of records per page (max 1000) |
| `after` | string | — | Cursor (`id` of last item from previous page) |
| `level` | string | — | Filter by exact log level: `trace`, `debug`, `info`, `warn`, `critical` |
| `min_level` | string | — | Filter by minimum log level (includes that level and above) |
| `search` | string | — | Substring match on `message` and `details` (`LIKE`). `message` is not indexed |
| `start_date` | string | — | Start date filter (ISO 8601 format) |
| `end_date` | string | — | End date filter (ISO 8601 format) |

#### Example Requests

```bash
# Get recent logs (default: 50 records)
curl -H "Authorization: Bearer <admin_token>" \
  http://localhost:7070/api/v1/sys/logs

# Next page using cursor
curl -H "Authorization: Bearer <admin_token>" \
  "http://localhost:7070/api/v1/sys/logs?limit=50&after=<cursor>"

# Filter by log level
curl -H "Authorization: Bearer <admin_token>" \
  "http://localhost:7070/api/v1/sys/logs?level=warn"

# Get all errors and warnings (min_level)
curl -H "Authorization: Bearer <admin_token>" \
  "http://localhost:7070/api/v1/sys/logs?min_level=warn"

# Search in log messages
curl -H "Authorization: Bearer <admin_token>" \
  "http://localhost:7070/api/v1/sys/logs?search=database"

# Filter by date range
curl -H "Authorization: Bearer <admin_token>" \
  "http://localhost:7070/api/v1/sys/logs?start_date=2024-01-01T00:00:00Z&end_date=2024-01-31T23:59:59Z"

# Combined filters
curl -H "Authorization: Bearer <admin_token>" \
  "http://localhost:7070/api/v1/sys/logs?min_level=warn&search=error&limit=20"
```

#### Response Format

```json
{
  "data": {
    "items_count": 50,
    "limit": 50,
    "has_more": true,
    "cursor": "log_id_abc123",
    "items": [
      {
        "id": "log_id_123",
        "timestamp": "2024-01-15T10:30:45Z",
        "level": "warn",
        "origin": "entitySchema",
        "message": "Foreign key validation warning",
        "details": "Additional details about the log entry",
        "created_at": "2024-01-15T10:30:45Z"
      }
    ]
  }
}
```

Pass the returned `cursor` value as the `after` parameter in subsequent requests to page through results. When `has_more` is `false`, you have reached the last page.

#### Log Levels

Log levels in order of severity (lowest to highest):

1. `trace` - Detailed debugging information
2. `debug` - General debugging information
3. `info` - Informational messages
4. `warn` - Warning messages
5. `critical` - Critical errors

When using `min_level`, all logs at that level and above are included. For example, `min_level=warn` includes `warn` and `critical` logs.

#### Error Responses

**503 Service Unavailable** - Log database not initialized:
```json
{
  "error": "Log database not initialized",
  "status": 503,
  "data": {}
}
```

**500 Internal Server Error** - Server error:
```json
{
  "error": "Failed to fetch logs: <error message>",
  "status": 500,
  "data": {}
}
```

---
