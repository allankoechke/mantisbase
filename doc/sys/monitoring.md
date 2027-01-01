---
title: Metrics and logs
description: Scrape Prometheus metrics and search server logs.
group: ops
order: 360
label: Metrics and logs
---

## Metrics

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

## Logs Endpoint

The logs endpoint provides access to system logs with filtering and cursor pagination. **Requires admin authentication.** Results are ordered by log `id` (descending).

`info`, `warn`, and `critical` are written to `mb_logs`. `debug` and `trace` go to the console unless `databaseDebugLogs` is **true** (see [Settings](settings.md)). Every database write is queued: the request thread does not wait on `mantis_logs.db`. `GET` waits for that queue to drain, so a line issued before the call is included. `search` is a `LIKE` scan over `message` and `details`; `message` is not indexed. HTTP access lines store `admin: true` in `data` when the caller used an admin session, opened the dashboard, or hit an admin-only route.

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/sys/logs` | Get system logs with filtering and pagination |

### Query Parameters

| Parameter | Type | Default | Description |
|-----------|------|---------|-------------|
| `limit` | integer | `50` | Number of records per page (max 1000) |
| `after` | string | — | Cursor (`id` of last item from previous page) |
| `level` | string | — | Filter by exact log level: `trace`, `debug`, `info`, `warn`, `critical` |
| `min_level` | string | — | Filter by minimum log level (includes that level and above) |
| `search` | string | — | Substring match on `message` and `details` (`LIKE`). `message` is not indexed |
| `start_date` | string | — | Start date filter (ISO 8601 format) |
| `end_date` | string | — | End date filter (ISO 8601 format) |
| `admin` | string | — | Admin HTTP requests: `hide` drops them, `only` keeps only those rows. Omit to return every matching log |

### Example Requests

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

# Hide dashboard and admin API traffic
curl -H "Authorization: Bearer <admin_token>" \
  "http://localhost:7070/api/v1/sys/logs?admin=hide"

# Show only admin HTTP requests
curl -H "Authorization: Bearer <admin_token>" \
  "http://localhost:7070/api/v1/sys/logs?admin=only"
```

### Response Format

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

### Log Levels

Log levels in order of severity (lowest to highest):

1. `trace` - Detailed debugging information
2. `debug` - General debugging information
3. `info` - Informational messages
4. `warn` - Warning messages
5. `critical` - Critical errors

When using `min_level`, all logs at that level and above are included. For example, `min_level=warn` includes `warn` and `critical` logs.

### Error Responses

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
