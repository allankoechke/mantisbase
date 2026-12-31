---
title: REST API
description: Base URL, namespaces, entity endpoints, and status codes.
group: rest
order: 100
label: Overview
---

MantisBase REST APIs. This page covers the basics: base URL, entity CRUD, and status codes. Focused pages cover the rest.

| Page | Contents |
|------|----------|
| [Schemas](schemas.md) | Schema CRUD, field types, hidden/password/secret, views, indexes, foreign keys |
| [Query and batch](query.md) | `limit`, `after`, `filter`, `sort`, `fields`, `expand`, and batch writes |
| [Realtime](realtime.md) | SSE, WebSocket, and user channels |
| [System](sys.md) | Health, metrics, backups, logs, admins, settings, SMTP, CORS, update |
| [Files](files.md) | Uploads, catalog, protected files, gallery modifiers |
| [Auth](auth.md) | Login, refresh, logout, OTP, OAuth, API keys |
| [Scripting](scripting.md) | First-class JavaScript custom routes, hooks, and migrations |
| [OpenAPI](openapi.yaml) | Machine-readable spec |
| [HTTP SDKs](sdk.md) | JavaScript, Python, Go, and C++ clients |

## In this section

- [Custom endpoints](api/custom-endpoints.md): Add your own routes, read request bodies, and redirect paths.
- [Middleware](api/middleware.md): Run checks before a request reaches its handler.
- [Admin dashboard](api/dashboard.md): Manage schemas, records, users, and settings in the browser.

## Base URL

When MantisBase is running locally:

```
http://localhost:7070/api/v1/
```

You can configure the port and host using command-line arguments:

```bash
mantisbase serve --port 8000 --host 127.0.0.1
```

### Response Security Headers

All HTTP responses include:

- `X-Content-Type-Options: nosniff`
- `X-Frame-Options: SAMEORIGIN`
- `Referrer-Policy: strict-origin-when-cross-origin`

### Reverse Proxies and Client IP

When running behind a reverse proxy or load balancer, set `MB_TRUSTED_PROXIES` to a comma-separated list of proxy IP addresses. Only then is `X-Forwarded-For` trusted for client-IP resolution (rate limits, logging). If unset, the direct peer address is used so the header cannot be spoofed. See [Docker Guide](docker.md#configuration).

---

## API Namespaces

All REST endpoints live under `/api/v1/` and are grouped by namespace:

| Prefix | Description |
|--------|-------------|
| `/api/v1/auth/` | MbEntity user authentication: token verify (`/verify`), plus per-entity login, email OTP login, refresh, logout, API keys, and OAuth |
| `/api/v1/entities/` | MbEntity record CRUD |
| `/api/v1/batch/entities/` | Batch create, update, and delete |
| `/api/v1/schemas/` | Schema management (admin only) |
| `/api/v1/files/` | Uploaded file serving |
| `/api/v1/health` | Readiness check (database + data directory) |
| `/api/v1/metrics` | Process counters for hub sizing (off unless enabled; loopback or admin) |
| `/api/v1/sys/logs/` | System logs (admin only) |
| `/api/v1/sys/admins/` | Admin accounts, admin auth, and initial setup |
| `/api/v1/sys/api-keys/` | Admin API key management |
| `/api/v1/sys/oauth/` | OAuth provider registry and entity enablement (admin) |
| `/api/v1/sys/settings/` | Application settings |
| `/api/v1/sys/update` | Check GitHub Releases and apply a newer binary (admin) |
| `/api/v1/realtime` | Server-Sent Events for live database changes |
| `WS /api/v1/realtime/ws` | WebSocket for live database changes |

---

## MbEntity Endpoints

MantisBase automatically exposes CRUD endpoints for each entity (table or view):

| Method | Endpoint                              | Description           |
|--------|---------------------------------------|-----------------------|
| GET    | `/api/v1/entities/<entity>`           | List all records      |
| GET    | `/api/v1/entities/<entity>/:id`       | Get a specific record |
| POST   | `/api/v1/entities/<entity>`           | Create a new record   |
| PATCH  | `/api/v1/entities/<entity>/:id`       | Update partial fields |
| DELETE | `/api/v1/entities/<entity>/:id`       | Delete a record       |
| POST   | `/api/v1/batch/entities/<entity>`     | Create many records   |
| PATCH  | `/api/v1/batch/entities/<entity>`     | Update many records   |
| DELETE | `/api/v1/batch/entities/<entity>`     | Delete many records   |

List, get, create, and update responses omit password fields and any field marked `"hidden": true`. `secret` fields are returned as `********`. Realtime change payloads omit password, secret, and hidden fields. Hidden fields are omitted for every caller, including admins. A `fields` projection cannot add them back. Admins can pass `decrypt_secrets=1` on GET to read decrypted secret values.

List, filter, sort, fields, expand, and batch details are in [Query and batch](query.md).

### Example Requests

<!-- tabs -->

**curl**

```bash
# List all users
curl http://localhost:7070/api/v1/entities/users

# Get specific user
curl http://localhost:7070/api/v1/entities/users/123

# Create a new user
curl -X POST http://localhost:7070/api/v1/entities/users \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '{"name": "John Doe", "email": "john@example.com"}'

# Update user
curl -X PATCH http://localhost:7070/api/v1/entities/users/123 \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '{"name": "Jane Doe"}'

# Delete user
curl -X DELETE http://localhost:7070/api/v1/entities/users/123 \
  -H "Authorization: Bearer <token>"

# Batch create
curl -X POST http://localhost:7070/api/v1/batch/entities/posts \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '[{"title": "One"}, {"title": "Two"}]'
```

**JavaScript**

```js
// List all users
const page = await mb.entity("users").list();

// Get specific user
let record = await mb.entity("users").getOne("123");

// Create a new user
record = await mb.entity("users").create({ name: "John Doe", email: "john@example.com" });

// Update user
const updated = await mb.entity("users").update("123", { name: "Jane Doe" });

// Delete user
await mb.entity("users").delete("123");

// Batch create
const result = await mb.entity("posts").batchCreate([{ title: "One" }, { title: "Two" }]);
```

**Python**

```python
# List all users
page = mb.entity("users").get_list()

# Get specific user
record = mb.entity("users").get_one("123")

# Create a new user
record = mb.entity("users").create({"name": "John Doe", "email": "john@example.com"})

# Update user
updated = mb.entity("users").update("123", {"name": "Jane Doe"})

# Delete user
mb.entity("users").delete("123")

# Batch create
result = mb.entity("posts").batch_create([{"title": "One"}, {"title": "Two"}])
```

**Go**

```go
// List all users
page, err := c.List(ctx, "users", mb.ListOptions{})

// Get specific user
record, err := c.Get(ctx, "users", "123")

// Create a new user
record, err = c.Create(ctx, "users", map[string]any{"name": "John Doe", "email": "john@example.com"})

// Update user
updated, err := c.Update(ctx, "users", "123", map[string]any{"name": "Jane Doe"})

// Delete user
err = c.Delete(ctx, "users", "123")

// Batch create
result, err := c.BatchCreate(ctx, "posts", []map[string]any{{"title": "One"}, {"title": "Two"}})
```

**C++**

```cpp
// List all users
auto page = mb.list("users");

// Get specific user
auto record = mb.get("users", "123");

// Create a new user
record = mb.create("users", {{"name", "John Doe"}, {"email", "john@example.com"}});

// Update user
auto updated = mb.update("users", "123", {{"name", "Jane Doe"}});

// Delete user
mb.remove("users", "123");

// Batch create
auto result = mb.batchCreate("posts", nlohmann::json::array({{{"title", "One"}}, {{"title", "Two"}}}));
```

<!-- /tabs -->

---

## Authentication

Entity routes evaluate that entity's access rules. A `public` rule allows guests. `auth`, `custom`, and admin-only (empty mode) need a valid JWT or API key in `Authorization: Bearer <token>`. Tables with `"has_api": false` have no entity REST routes.

See [Authentication API](auth.md).

### HTTP status codes

| Code | Meaning |
|------|---------|
| `401 Unauthorized` | Missing, invalid, or expired credentials (no valid JWT or API key) |
| `403 Forbidden` | Valid credentials, but the authenticated user is not permitted to access the resource (access rules, admin-only routes, custom expressions) |
| `503 Service Unavailable` | The route is temporarily disabled (for example, by an environment gate such as `MB_DISABLE_ADMIN_MUTATIONS`) |

---

## File Handling

Files uploaded via multipart/form-data are stored and served at `GET /api/v1/files/<entity>/<filename>`. Multipart updates keep omitted file fields. `field+` appends and `field-` removes stored names. See [File Handling](files.md).
