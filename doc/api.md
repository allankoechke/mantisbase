@page docs_rest_api REST API Reference Guide

MantisBase provides auto-generated RESTful APIs for interacting with database entities. This document covers the entity endpoints, schema management, realtime (SSE) API for live database change notifications (SQLite and PostgreSQL), and request handling.

---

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

When running behind a reverse proxy or load balancer, set `MB_TRUSTED_PROXIES` to a comma-separated list of proxy IP addresses. Only then is `X-Forwarded-For` trusted for client-IP resolution (rate limits, logging). If unset, the direct peer address is used so the header cannot be spoofed. See [Docker Guide](docker.md#environment-variables).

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

### Example Requests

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

---

## Authentication

All entity endpoints require authentication via JWT tokens. Include the token in the `Authorization` header:

```
Authorization: Bearer <token>
```

For authentication endpoints, see [Authentication API](auth.md).

### HTTP status codes

| Code | Meaning |
|------|---------|
| `401 Unauthorized` | Missing, invalid, or expired credentials (no valid JWT or API key) |
| `403 Forbidden` | Valid credentials, but the authenticated user is not permitted to access the resource (access rules, admin-only routes, custom expressions) |
| `503 Service Unavailable` | The route is temporarily disabled (for example, by an environment gate such as `MB_DISABLE_ADMIN_MUTATIONS`) |

---

## Middlewares

Middlewares are functions that run before your route handler, allowing you to add authentication, authorization, and request processing logic.

### Default Middlewares

Every endpoint automatically has two middlewares applied globally:

1. **`getAuthToken()`** - Extracts JWT token from `Authorization` header and stores it in request context
2. **`hydrateContextData()`** - Validates token, fetches user data from database, and populates request context with user information

Additionally, entity endpoints automatically have:
3. **`hasAccess(entity_name)`** - Evaluates entity access rules to determine if the authenticated user can perform the requested operation. Called automatically by entity endpoints to confirm access rules before data query.

### Available Middlewares

You can use these middlewares when creating custom endpoints:

| Middleware | Description | Usage |
|------------|-------------|-------|
| `getAuthToken()` | Extract token from Authorization header | Applied globally to all routes |
| `hydrateContextData()` | Validate token and load user data | Applied globally to all routes |
| `hasAccess(entity_name)` | Check entity access rules | Applied automatically to entity endpoints |
| `requireAdminAuth()` | Require admin authentication | Blocks non-admin users |
| `requireExprEval(expr)` | Custom expression gate on a route | Evaluates `auth` / `req` context; **403** `"Access denied!"` when the expression is false (no upfront auth requirement) |
| `requireEntityAuth(entity_name)` | Require auth from a specific entity | **401** without valid credentials; **403** when authenticated as another entity |
| `requireAdminOrEntityAuth(entity_name)` | Require admin or entity auth | **401** without valid credentials; **403** when authenticated as neither admin nor the given entity |
| `requireGuestOnly()` | Require no authentication | Blocks authenticated users, only allows guests |
| `rateLimit(max_requests, window_seconds, use_user_id)` | Rate limiting middleware | Limits requests per time window by IP or user ID |
| `envGateMiddleware(env_var, block_when_truthy)` | Environment gate | Blocks with **503** when the env var is truthy (`true`, `1`, `on`, `yes`); otherwise the request continues |

#### `envGateMiddleware`

Blocks route execution when an environment variable matches a configured truthy value. The env var is read on each request (not cached at startup).

```cpp
// Block admin account mutations when MB_DISABLE_ADMIN_MUTATIONS is set to true/1/on/yes
router.Post("/api/v1/sys/admins", handler, {
    requireAdminAuth(),
    envGateMiddleware("MB_DISABLE_ADMIN_MUTATIONS", true)
});
```

| Env value | Behavior |
|-----------|----------|
| Unset | Normal operation |
| `false`, `0`, or any other non-truthy string | Normal operation (ignored) |
| `true`, `1`, `on`, `yes`, `t` | **503** — `{"status":503,"error":"Resource action temporarily disabled","data":{}}` |

See [Docker environment variables](docker.md#environment-variables) for production flags.

### Using Middlewares

When creating custom endpoints, you can specify middlewares as the third parameter:

```cpp
// Require admin authentication
router.Get("/api/v1/admin/stats", [](MbRequest& req, MbResponse& res) {
    res.sendJSON(200, {{"stats", "data"}});
}, {requireAdminAuth()});

// Require authentication from specific entity
router.Get("/api/v1/users/profile", [](MbRequest& req, MbResponse& res) {
    auto auth = req.get<json>("auth", json::object());
    std::string userId = auth["id"];
    // ... return user profile
}, {requireEntityAuth("users")});

// Allow admins OR users from specific entity
router.Get("/api/v1/posts/draft", [](MbRequest& req, MbResponse& res) {
    // ... return draft posts
}, {requireAdminOrEntityAuth("users")});

// Guest-only endpoint (no authentication required)
router.Get("/api/v1/public/info", [](MbRequest& req, MbResponse& res) {
    res.sendJSON(200, {{"info", "public data"}});
}, {requireGuestOnly()});

// Custom expression evaluation
router.Get("/api/v1/restricted", [](MbRequest& req, MbResponse& res) {
    // ... handler
}, {requireExprEval("auth.id != \"\" && auth.user.verified == true")});

// Rate limiting by IP address (100 requests per minute)
router.Get("/api/v1/data", [](MbRequest& req, MbResponse& res) {
    res.sendJSON(200, {{"data", "response"}});
}, {rateLimit(100, 60, false)});

// Rate limiting by user ID (10 requests per second)
router.Post("/api/v1/upload", [](MbRequest& req, MbResponse& res) {
    // ... handler
}, {rateLimit(10, 1, true)});

// Multiple middlewares (executed in order)
router.Post("/api/v1/sensitive", [](MbRequest& req, MbResponse& res) {
    // ... handler
}, {
    requireAdminAuth(),
    requireExprEval("req.body.priority <= 5")
});
```

### Accessing User Data in Handlers

After middlewares run, you can access authenticated user data from the request context:

```cpp
router.Get("/api/v1/me", [](MbRequest& req, MbResponse& res) {
    // Get auth data from context (set by middlewares)
    auto auth = req.get<json>("auth", json::object());
    
    if (auth["type"] == "guest") {
        res.sendJSON(401, {{"error", "Not authenticated"}});
        return;
    }
    
    // Access user information
    std::string userId = auth["id"];
    std::string userEntity = auth["entity"];
    json userData = auth["user"]; // Full user record from database
    
    res.sendJSON(200, {{"user", userData}});
});
```

> **Note**: Middlewares execute in the order they are specified. If a middleware returns `HandlerResponse::Handled`, subsequent middlewares and the handler are skipped.

---

## Schema Management API

Schema management endpoints allow you to create, read, update, and delete entity schemas. **These endpoints require admin authentication only.**

| Method | Endpoint                              | Description              |
|--------|---------------------------------------|--------------------------|
| GET    | `/api/v1/schemas`                     | List all schemas         |
| GET    | `/api/v1/schemas/:schema_name_or_id`  | Get a specific schema     |
| POST   | `/api/v1/schemas`                     | Create a new schema      |
| PATCH  | `/api/v1/schemas/:schema_name_or_id` | Update a schema           |
| DELETE | `/api/v1/schemas/:schema_name_or_id` | Delete a schema           |

### Example: Create a Schema

**Base MbEntity (Standard Table):**

```bash
curl -X POST http://localhost:7070/api/v1/schemas \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{
    "name": "posts",
    "type": "base",
    "fields": [
      {"name": "title", "type": "string", "required": true},
      {"name": "content", "type": "string"},
      {"name": "author_id", "type": "string", "required": true}
    ],
    "rules": {
      "list": {"mode": "public", "expr": "auth.id != \"\""},
      "get": {"mode": "auth", "entity": "users"},
      "add": {"mode": "auth"},
      "update": {"mode": "auth", "entity": "users,students"},
      "delete": {"mode": "custom", "expr": "auth.entity == \"mb_admins\""}
    }
  }'
```

**View MbEntity (SQL View):**

```bash
curl -X POST http://localhost:7070/api/v1/schemas \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{
    "name": "published_posts",
    "type": "view",
    "view_query": "SELECT * FROM posts WHERE status = '\''published'\''",
    "rules": {
      "list": {"mode": "public", "expr": ""},
      "get": {"mode": "public", "expr": ""}
    }
  }'
```

**MbAuth MbEntity (Authentication Table):**

```bash
curl -X POST http://localhost:7070/api/v1/schemas \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{
    "name": "users",
    "type": "auth",
    "fields": [
      {"name": "email", "type": "string", "required": true, "is_unique": true},
      {"name": "full_name", "type": "string"}
    ],
    "rules": {
      "list": {"mode": "auth", "expr": ""},
      "get": {"mode": "auth", "expr": ""},
      "add": {"mode": "public", "expr": ""},
      "update": {"mode": "custom", "expr": "auth.id == req.body.id"},
      "delete": {"mode": "", "expr": ""}
    },
    "auth": {"password": true, "otp": false, "oauth": false, "requireEmailVerification": false}
  }'
```

`auth` is only valid on auth entities. Password login defaults to enabled. OTP and OAuth default to disabled. `requireEmailVerification` defaults to off. Change the flags with an admin `PATCH /api/v1/schemas/<name>`; other clients receive **403** on a disabled login route. Auth tables also store `email_verified` (default `false`). Admin accounts do not. See [Authentication API](auth.md#login-methods).

### MbEntity Types

MantisBase supports three entity types:

| Type | Description | Fields | Special Properties |
|------|-------------|--------|-------------------|
| `base` | Standard database table | Yes | Standard CRUD operations |
| `auth` | Authentication entity | Yes | Includes password, email, and user management fields automatically |
| `view` | SQL view (read-only) | No | Requires `view_query` instead of fields |

### MbEntity Name Validation

MbEntity names must follow these rules:
- **Alphanumeric and underscores only** - Only letters, numbers, and `_` characters allowed
- **Maximum 64 characters** - Names cannot exceed 64 characters
- **Not empty** - Names must contain at least one character

Invalid names will be rejected with a 400 error.

### Field Name Validation

Field names follow the same rules as entity names:

- **Alphanumeric and underscores only** — letters, numbers, and `_`
- **Maximum 64 characters**
- **Not empty**

Invalid field names are rejected with a **400** error when creating or updating schemas.

### Hidden and read-only fields

| Property | Type | Default | Meaning |
|----------|------|---------|---------|
| `hidden` | bool | `false` | Store the value, but leave it out of list, get, create, and update responses, and out of realtime payloads. |
| `writable` | bool | `true` | When `false`, create and update reject the field with **400**. |

A hidden field stays writable for a caller who passes the `add` or `update` rule. Set `"writable": false` when the value must not be sent by clients.

A field named `password`, or any field typed `password`, is always hidden. Setting `"hidden": false` on it has no effect.

```json
{"name": "api_token", "type": "string", "hidden": true}
{"name": "legacy_code", "type": "string", "writable": false}
{"name": "pin", "type": "password"}
{"name": "smtp_key", "type": "secret"}
```

### Password and secret fields

| Type | Storage | Default API read | Notes |
|------|---------|------------------|-------|
| `password` | bcrypt hash | omitted | `@password` is applied from the type. Updates that send `********` leave the hash unchanged. Login and password reset use the password-typed field. |
| `secret` | AES-256-GCM (`MB_FIELD_ENCRYPTION_KEY`) | `********` | Plaintext is capped at 4096 characters. Missing key fails writes except the `--dev` fallback. Do not reuse `MB_JWT_SECRET`. |

Existing auth schemas that stored `password` as `string` are rewritten to type `password` on startup. Stored bcrypt hashes are not re-hashed. To turn a plaintext `string` into `secret`, change the type and write the value again, or run a controlled migration that encrypts existing rows. Until that write, server-side decrypt treats unprefixed values as legacy plaintext.

### View Query Validation

`view` entities require a `view_query` that:

- Is a single `SELECT` or `WITH ... SELECT` (case-insensitive after trimming)
- Contains **no semicolons** (multiple statements are rejected)
- Contains **no SQL comments** (`--` or `/* */`) that could hide a second statement
- Contains **no DDL/DML keywords** (e.g. `INSERT`, `UPDATE`, `DELETE`, `DROP`, `ATTACH`)
- Returns an **`id` column** in the result set (select `id`, `… AS id`, or `SELECT *` from a table that has `id`)

Invalid view queries are rejected with a **400** error. If the query passes these checks but the database rejects `CREATE VIEW`, or the created view has no `id` column, the response is also **400**.

View entities are read-only: row create/update/delete returns **400** (`Views are read-only`). Deleting the schema drops the underlying SQL view.

### Updating Schemas

When updating a schema, you can add, update, or remove fields:

```bash
curl -X PATCH http://localhost:7070/api/v1/schemas/posts \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{
    "fields": [
      {"name": "new_field", "type": "string"},           // Add new field
      {"id": "field_id_123", "type": "text"},            // Update existing field by ID
      {"id": "old_field_id", "op": "delete"}              // Remove field
    ]
  }'
```

**Field Operations:**
- **Add**: Include a field with a `name` that doesn't exist
- **Update**: Include a field with an existing `id`
- **Delete**: Include a field with an existing `id` and `"op": "delete"` or `"op": "remove"`

Index `name` and `columns` must be 1–64 letters, digits, or underscores. Any other character returns **400** and the index is not created.

On SQLite, changes to `required`, `unique`, `primary_key`, foreign keys, or column defaults rebuild the table inside one transaction and recreate realtime triggers. The request returns **400** when that rebuild would drop data: a `required` column that already contains nulls, a `unique` or primary-key column whose values are not unique, or a type change that cannot hold the existing values. The error names the column.

> ⚠️ **Admin Only**: All schema endpoints require admin authentication. Regular users cannot access these endpoints.

---

## Query Parameters

MbEntity list endpoints use cursor-based pagination. The default order is record `id` ascending. `sort` always appends `id` as a tie-break so `after` stays stable.

| Parameter | Default | Description |
|-----------|---------|-------------|
| `limit` | `50` | Number of records to return (1–500) |
| `after` | — | Cursor (`id` of the last item from the previous page). Reuse the same `sort` and `filter` on the next page. |
| `filter` | — | URL-encoded JSON object of field filters. A scalar is equality, e.g. `{"status":"active"}`. An object may use `eq`, `ne`, `gt`, `gte`, `lt`, `lte`, `in`, `like`, and `null`. |
| `sort` | `id:asc` | Comma-separated `field` or `field:asc` / `field:desc` |
| `fields` | — | Comma-separated or JSON list of columns to return. `id` is always included. Also valid on `GET /api/v1/entities/<entity>/:id`. |
| `expand` | — | Comma-separated foreign-key field names to load related records (depth 1). Also valid on `GET /api/v1/entities/<entity>/:id`. |

**Example:**

```bash
# First page
curl "http://localhost:7070/api/v1/entities/posts?limit=20"

# Next page (using cursor from previous response)
curl "http://localhost:7070/api/v1/entities/posts?limit=20&after=<cursor>"

# Filtered list
curl "http://localhost:7070/api/v1/entities/posts?filter=%7B%22status%22%3A%22active%22%7D"

# Range and membership filters
curl "http://localhost:7070/api/v1/entities/posts?filter=%7B%22price%22%3A%7B%22gte%22%3A10%2C%22lt%22%3A20%7D%7D"
curl "http://localhost:7070/api/v1/entities/posts?filter=%7B%22status%22%3A%7B%22in%22%3A%5B%22active%22%2C%22draft%22%5D%7D%7D"

# Sort and project columns
curl "http://localhost:7070/api/v1/entities/posts?sort=created:desc&fields=id,title"

# Expand a foreign-key field on get or list
curl "http://localhost:7070/api/v1/entities/posts/<id>?expand=author"
curl "http://localhost:7070/api/v1/entities/posts?expand=author"
```

**Response:**

```json
{
  "status": 200,
  "data": {
    "items_count": 20,
    "limit": 20,
    "has_more": true,
    "cursor": "019c1b81-364b-7000-8120-b5416b2c42c2",
    "items": [...]
  },
  "error": ""
}
```

When `has_more` is `false`, you have reached the last page.

### Batch create, update, and delete

Batch routes use the same `add`, `update`, and `delete` access rules as the single-record endpoints. Custom rules are evaluated once per item, with that item as `req.body`. If any item fails a custom rule, the request returns **403** and writes nothing.

The body is a JSON array of at most 100 items. Create items are record objects. Update items are objects that include `id`. Delete items are id strings or `{ "id": "..." }` objects. `{ "records": [...] }` and `{ "ids": [...] }` wrappers are also accepted.

Successful batch calls return `{ items, ok, failed }`. Each item has its own `status`. The HTTP status is **201** or **200** when every item succeeds, **207** when some items fail after validation, and **400** when the body is invalid. File fields are not accepted; use the single-record multipart endpoints.

```bash
curl -X PATCH http://localhost:7070/api/v1/batch/entities/posts \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '[{"id": "<id>", "title": "Updated"}]'

curl -X DELETE http://localhost:7070/api/v1/batch/entities/posts \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '["<id>"]'
```

### Sort, filter operators, and field projection

`sort=created:desc` orders by `created` descending, then `id` ascending. Pass the previous page `cursor` as `after` with the same `sort`.

Filter operators:

| Operator | Meaning |
|----------|---------|
| `eq` / scalar | Equal |
| `ne` | Not equal |
| `gt`, `gte`, `lt`, `lte` | Range comparison |
| `in` | Value is in a non-empty array (at most 100 entries) |
| `like` | SQL `LIKE` pattern, at most 128 characters |
| `null` | `true` for `IS NULL`, `false` for `IS NOT NULL`. A JSON `null` value is also `IS NULL`. |

Unknown fields or operators return **400**. `like` is limited to string and single-file fields. Range operators apply to string, int, double, date, and single-file fields.

Date filters accept `YYYY-MM-DD`, `YYYY-MM-DDTHH:MM:SS`, a trailing `Z`, or a numeric offset such as `+03:00`. Date-only values use `00:00:00`. The canonical stored form is UTC `YYYY-MM-DD HH:MM:SS`.

`fields=id,title` returns only those columns. `id` is always included. Password and hidden fields stay omitted even when named. Unknown field names return **400**.

### Expand foreign keys

`expand` names foreign-key fields on the requested entity. A successful expand replaces the stored id with the related record. Expansion is depth 1: related records keep their own foreign-key ids.

Each expand field is loaded with one `WHERE <referenced field> IN (...)` query for the current page (at most 500 unique related keys per field). Related rows omit password and hidden fields; `secret` values stay masked.

The related entity's access rules still apply. A single-record GET uses the related `get` rule. A list uses the related `list` and `get` rules. If the caller cannot read the related row, the response keeps the original id and does not include the related fields.

Unknown expand names, names that are not foreign keys, and empty tokens return **400**.

---

## Custom Endpoints

You can create custom API endpoints using the router:

```cpp
router.Get("/api/v1/custom", [](MbRequest& req, MbResponse& res) {
    res.sendJSON(200, {{"message", "Custom endpoint"}});
}, {requireAdminAuth()});
```

### Request bodies: JSON and file uploads

PUT/PATCH/POST handlers share the single `(req, res)` signature. Both JSON
and `multipart/form-data` bodies are read through `MbRequest` (parsed lazily,
once per request):

| Method | Behavior |
|---|---|
| `req.jsonBody()` | Unified parsed body. JSON requests return the parsed body and throw `MbException(400)` on malformed JSON; multipart requests return an empty object until `parseFormDataToEntity()` maps the fields. |
| `req.bodyAsJson()` | Non-throwing alternative returning a `{body, error}` pair. |
| `req.isMultipartFormData()` | `true` when the body is `multipart/form-data`. |
| `req.formData()` | Multipart parts (text and file fields: `name`, `content`, `filename`, `content_type`); empty for JSON bodies. |
| `req.filesMetadata()` | File metadata keyed by form field name, available after `parseFormDataToEntity()`. |
| `req.parseFormDataToEntity(entity)` | Map multipart fields onto an entity for create/update (no-op for JSON). |
| `req.writeFiles(entity_name)` / `req.undoWrittenFiles(entity_name)` | Persist uploaded files / roll them back on failure (no-ops for JSON). |

A custom endpoint accepting both JSON and file uploads:

```cpp
router.Post("/api/v1/documents", [](MbRequest& req, MbResponse& res) {
    try {
        const auto entity = req.mbApp().entity("documents");

        req.parseFormDataToEntity(entity); // no-op for JSON bodies
        const json &body = req.jsonBody(); // throws 400 on malformed JSON

        if (const auto err = MbValidators::validateRequestBody(entity, body);
            err.has_value()) {
            res.sendJSON(400, {
                {"error", err.value()},
                {"status", 400},
                {"data", json::object()}
            });
            return;
        }

        req.writeFiles("documents"); // no-op for JSON bodies
        auto record = entity.create(body);
        res.sendJSON(201, {
            {"error", ""},
            {"status", 201},
            {"data", record}
        });
    } catch (const MbException &e) {
        req.undoWrittenFiles("documents");
        res.sendJSON(e.code(), {
            {"error", e.what()},
            {"status", e.code()},
            {"data", json::object()}
        });
    }
});
```

Uploaded files are served at `GET /api/v1/files/<entity>/<filename>`. Per-file rules can be overridden with `PATCH /api/v1/files/<entity>/<filename>`. Authenticated custom files use `POST/GET /api/v1/files` and `/api/v1/files/@scripts/<filename>`.
See [File Handling](files.md) for more details.

### Path redirects

Redirect one path to another without writing a handler. The default is a `302 Found` redirect for `GET` requests; pass an explicit 3xx status and method constraints to customize, or an empty constraint list to allow all methods:

```cpp
// GET /api/v1/legacy -> 302 to /api/v1/custom
router.redirect("/api/v1/legacy", "/api/v1/custom");

// Permanent redirect for several methods
router.redirect("/api/v1/old-upload", "/api/v1/custom", 301, {"GET", "POST"});
```

Check the [Embedding Guide](embedding.md) for more details.

---

## File Handling

Files uploaded via multipart/form-data are stored and can be accessed at:

```
GET /api/v1/files/<entity>/<filename>
```

Multipart updates keep omitted file fields. `field+` appends and `field-` removes stored names. See [File Handling](files.md) for field options, protected files, catalog rules, and `@scripts` uploads.

---

### Foreign Key Relationships

Foreign keys allow you to establish relationships between entities. When creating or updating schemas with foreign key fields, MantisBase automatically validates the relationships.

#### Foreign Key Structure

Foreign keys are defined using a `foreign_key` object in the field definition:

```json
{
  "name": "post_id",
  "type": "string",
  "foreign_key": {
    "entity": "posts",
    "field": "id",
    "on_update": "CASCADE",
    "on_delete": "CASCADE"
  }
}
```

#### Foreign Key Properties

| Property | Type | Required | Default | Description |
|----------|------|----------|---------|-------------|
| `entity` | string | Yes | - | Name of the referenced entity (table) |
| `field` | string | No | `"id"` | Column name in the referenced entity |
| `on_update` | string | No | `"RESTRICT"` | Action when referenced record is updated |
| `on_delete` | string | No | `"RESTRICT"` | Action when referenced record is deleted |

#### Foreign Key Policies

Both `on_update` and `on_delete` support the following policies:

| Policy | Description |
|--------|-------------|
| `CASCADE` | Automatically update/delete related records |
| `SET NULL` | Set foreign key field to NULL when referenced record is updated/deleted |
| `RESTRICT` | Prevent update/delete if related records exist (default) |
| `NO ACTION` | Similar to RESTRICT, but checked after the operation |
| `SET DEFAULT` | Set foreign key field to its default value |

#### Foreign Key Validation

When creating or updating schemas with foreign keys, MantisBase automatically validates:

1. **Referenced MbEntity Exists** - The entity referenced by `foreign_key.entity` must exist (create the target first, or use a self-reference)
2. **Referenced Field Exists** - The field specified in `foreign_key.field` must exist in the referenced entity
3. **Type Match** - The FK field type must match the referenced field type (e.g. string→string, int→int)

Validation failures return **400** before DDL runs.

Reads can include the related row with `expand=<fk field>` on get and list. See [Query Parameters](#query-parameters).

#### Examples

**Example 1: Comments with Post Reference**

```json
{
  "name": "comments",
  "type": "base",
  "fields": [
    {"name": "content", "type": "string", "required": true},
    {
      "name": "post_id",
      "type": "string",
      "required": true,
      "foreign_key": {
        "entity": "posts",
        "field": "id",
        "on_delete": "CASCADE"
      }
    }
  ]
}
```

**Example 2: User Profile with User Reference**

```json
{
  "name": "profiles",
  "type": "base",
  "fields": [
    {"name": "bio", "type": "string"},
    {
      "name": "user_id",
      "type": "string",
      "required": true,
      "foreign_key": {
        "entity": "users",
        "field": "id",
        "on_update": "CASCADE",
        "on_delete": "CASCADE"
      }
    }
  ]
}
```

**Example 3: Removing a Foreign Key**

To remove a foreign key constraint, set `foreign_key` to `null`:

```bash
PATCH /api/v1/schemas/comments
{
  "fields": [
    {
      "id": "post_id_field_id",
      "foreign_key": null
    }
  ]
}
```

#### Constraint Naming

Foreign key constraints are automatically named using the pattern: `fk_<table_name>_<field_name>`

For example, a foreign key on `post_id` in the `comments` table would create a constraint named `fk_comments_post_id`.

---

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

Password handling is the same for the dashboard, PATCH, and `app.settings().set`:

- **GET** and `app.settings().get("smtp")` / `configs()` return a non-empty password as `"********"`. An empty password stays `""`.
- Sending `"********"`, or omitting `password`, keeps the stored password.
- Sending `""` clears the stored password.
- Any other string replaces it.

The dashboard password box is filled with that mask when a password is already stored. Leave the mask as it is, or clear the box, to keep the current password. Type a new value to replace it. The dashboard cannot clear a stored password; send `"password": ""` through the API or a script to remove it. A password that is literally eight asterisks cannot be stored, because that string means "keep the current value".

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

## Realtime API

MantisBase provides **realtime database change notifications** over **Server-Sent Events (SSE)** for both SQLite and PostgreSQL backends. Clients subscribe to topics (entity names and optionally specific row IDs) and receive live `insert`, `update`, and `delete` events as they occur.

Authenticated clients can also open **user channels**: named in-memory streams that fan out JSON payloads without writing `mb_change_log`. Subscribe with the topic `ch:<name>`.

Fan-out looks up subscribers by topic. Each event is serialized once per transport and queued on a per-connection outbound buffer. A slow client is disconnected when that buffer is full; other subscribers still receive the event.

On SQLite, entity triggers write a compact `mb_change_log` row: the record id and the changed column names. The worker loads the public row only when an SSE or WebSocket client is subscribed to that entity or record. Delete events still carry a null body. Consumed rows are pruned so the log cannot grow without bound. PostgreSQL continues to deliver the row through `LISTEN`/`NOTIFY`.

### Endpoints

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/realtime` | Open an SSE connection (optional initial `topics`). Returns `client_id` in the `connected` event. Returns **503** when SSE is disabled or the session cap is reached. |
| POST | `/api/v1/realtime` | Set topics for an existing session. Returns granted topics and a `denied` list. |
| POST | `/api/v1/realtime/channels` | Create an in-memory channel. Requires authentication. |
| POST | `/api/v1/realtime/channels/{name}` | Publish a JSON payload to current subscribers of `ch:{name}`. |
| DELETE | `/api/v1/realtime/channels/{name}` | Delete a channel. Owner only. Listeners receive a terminal `closed` event. |

### Authentication

Realtime connections accept optional credentials via `?token=` (overrides header) or `Authorization: Bearer <token>`. Invalid or expired tokens at connect time are treated as **guest**. MbAuth can be upgraded on subscribe (POST or WS `subscribe` message) but cannot be downgraded or switched to another user.

Session IDs use the prefixes `rt_sse_...` and `rt_ws_...`.

Connect-only sessions with no subscribed topics are closed after **60 seconds**. Authenticated sessions expire when the JWT/session is revoked or expires; idle subscribed sessions are closed after **10 minutes**.

### GET /api/v1/realtime — Open SSE connection

Establishes a long-lived SSE stream. Topics are optional on connect; use POST to subscribe after receiving `client_id`.

**Query parameters**

| Parameter | Type | Required | Description |
|-----------|------|----------|-------------|
| `topics` | string | No | Comma-separated list of topics. Each topic is an entity name (e.g. `posts`), `entity:row_id`, or a user channel `ch:<name>`. Granted topics are filtered by access rules; denied topics appear in the `connected` event when present. |
| `token` | string | No | JWT or API key. Overrides `Authorization` when both are set. |

**Example (connect only)**

```bash
curl -N "http://localhost:7070/api/v1/realtime"
```

**Example (connect with public topics)**

```bash
curl -N "http://localhost:7070/api/v1/realtime?topics=posts,users"
```

**Response**

- **Content-Type:** `text/event-stream`
- **Connection:** keep-alive

The stream sends events in SSE format. Each event has an `event` type and a `data` line (JSON).

### POST /api/v1/realtime — Subscribe / update session

Sets the topic list for an existing SSE session (replaces prior subscriptions). Pass optional auth to upgrade from guest.

**Request body (JSON)**

| Field | Type | Required | Description |
|-------|------|----------|-------------|
| `client_id` | string | Yes | Session ID from the `connected` event (`rt_sse_...`). |
| `topics` | array | Yes | Topics to subscribe to. Empty array clears subscriptions. |
| `token` | string | No | JWT or API key for auth upgrade (alternative to `Authorization` header). |

**Response (200)**

```json
{
  "client_id": "rt_sse_1769987962000_0abc1",
  "topics": ["posts"],
  "denied": [
    { "topic": "private_items", "reason": "forbidden", "status": 403 }
  ]
}
```

MbAuth downgrade or switching to another user returns **403**.

**Example**

```bash
curl -X POST http://localhost:7070/api/v1/realtime \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '{
    "client_id": "rt_sse_1769987962000_0abc1",
    "topics": ["posts", "comments"]
  }'
```

### SSE event types

| Event | Description |
|-------|-------------|
| `connected` | Sent once when the SSE connection is established. Contains `client_id`, `topics`, and `timestamp`. |
| `ping` | Keep-alive sent periodically (every ~30 s). Contains `timestamp`. |
| `change` | A database change (insert, update, or delete) for a subscribed topic. |
| `message` | A user-channel publish for a subscribed `ch:<name>` topic. |
| `closed` | Terminal channel event after delete or owner disconnect. |
| `error` | Session error (e.g. `token_expired`). Connection may close afterward. |

### Event data format

**connected**

```json
{
  "client_id": "rt_sse_1769987962000_0abc1",
  "topics": ["posts", "users"],
  "timestamp": 1769987962
}
```

**ping**

```json
{"timestamp": 1769988043}
```

**change**

| Field | Type | Description |
|-------|------|-------------|
| `action` | string | One of `insert`, `update`, `delete`. |
| `entity` | string | MbEntity (table) name. |
| `row_id` | string | ID of the affected row. |
| `topic` | string | Topic that matched (entity or `entity:row_id`). |
| `timestamp` | number | Unix timestamp of the change. |
| `data` | object \| null | For `insert` and `update`, the row payload; for `delete`, `null`. Password fields on auth entities are omitted. |

**Example change (insert)**

```json
{
  "action": "insert",
  "data": {
    "created": "2026-02-02T02:19:38",
    "id": "019c1b81-364b-7000-8120-b5416b2c42c2",
    "updated": "2026-02-02T02:19:38"
  },
  "entity": "test",
  "row_id": "019c1b81-364b-7000-8120-b5416b2c42c2",
  "timestamp": 1769988013,
  "topic": "test"
}
```

**Example change (delete)**

```json
{
  "action": "delete",
  "data": null,
  "entity": "test",
  "row_id": "019c1b81-1501-7000-9d65-1541c14f99b7",
  "timestamp": 1769988013,
  "topic": "test"
}
```

### Access control

Realtime endpoints use the same access rules as entity `list` and `get`:

- Subscribing to an entity (e.g. `posts`) requires **list** access on that entity.
- Subscribing to a specific row (e.g. `posts:&lt;id&gt;`) requires **get** access.

Invalid or unauthorized topics result in `400`, `401`, or `403` responses depending on whether the request is malformed, unauthenticated, or forbidden by access rules.

### Backend support

Realtime is supported for:

- **SQLite** — Change detection via polling.
- **PostgreSQL** — Change detection via `LISTEN`/`NOTIFY` and triggers.

---

## WebSocket Realtime API

In addition to SSE, MantisBase provides a **WebSocket endpoint** for realtime notifications. It uses the same topic model as SSE.

### Endpoint

```
WS /api/v1/realtime/ws
```

### Connection

Authentication is **optional** at connect. Supply a JWT or API key (`mb_sk_...`) via `?token=` (overrides header) or `Authorization: Bearer <token>`. Invalid tokens are treated as guest. You receive a `client_id` immediately and subscribe afterward.

```javascript
const ws = new WebSocket("ws://localhost:7070/api/v1/realtime/ws");

ws.onopen = () => {
  // guest connect; pass token in subscribe to upgrade auth
  ws.send(JSON.stringify({
    type: "subscribe",
    token: token,
    topics: ["posts", "users"]
  }));
};

ws.onmessage = (event) => {
  const msg = JSON.parse(event.data);
  console.log(msg);
};
```

### Welcome message

On connect, the server sends:

```json
{
  "type": "connected",
  "client_id": "rt_ws_1769987962000_0abc1",
  "topics": []
}
```

### Subscribing

Send `{ "type": "subscribe", "topics": [...] }`. Optional `token` upgrades auth (for browsers that cannot set headers after connect). `{ "type": "auth", "token": "..." }` is equivalent to a token-only upgrade.

Topics follow the same format as SSE — entity name or `entity:row_id`. Subscribing **replaces** the current topic set.

```json
{ "type": "subscribe", "topics": ["posts", "comments"], "token": "<jwt>" }
```

The `subscribed` acknowledgement lists granted topics and denied failures:

```json
{
  "type": "subscribed",
  "topics": ["posts"],
  "denied": [{ "topic": "private_items", "reason": "forbidden", "status": 403 }]
}
```

### Change events

MbDatabase changes are delivered in the same format as SSE `change` events:

```json
{
  "action": "insert",
  "entity": "posts",
  "row_id": "019c1b81-364b-7000-8120-b5416b2c42c2",
  "topic": "posts",
  "timestamp": 1769988013,
  "data": { "id": "019c1b81-364b-7000-8120-b5416b2c42c2", "created": "2026-02-02T02:19:38" }
}
```

WebSocket change events include `"type": "change"` plus the same fields as SSE. Channel messages use `"type": "channel.message"` and terminal events use `"type": "channel.closed"`.

WebSocket realtime can be disabled by setting the environment variable `MB_DISABLE_REALTIME_WS=1` (or `true`). SSE can be disabled with `MB_DISABLE_REALTIME_SSE=1`. When the WebSocket session cap is reached, the server sends an error JSON message and closes the socket with code 1008.

### User channels

A channel is a named stream, not a table. Create, publish, and delete do not insert into `mb_change_log` and do not fire entity triggers. Channel state lives in memory and is cleared on restart.

Channel names use `[A-Za-z0-9_-]` and the configured max length. Subscribe with topic `ch:<name>`. `publish` and `subscribe` accept `public`, `auth`, or `owner` (defaults: `auth`). Create requires authentication (**401** for guests). Exceeding a name, payload, channel, or subscriber cap returns **4xx** and does not allocate a new channel.

Deleting a channel, or disconnecting the owner's last remaining SSE/WebSocket session, closes the channel and notifies current listeners.

**Create**

```bash
curl -X POST http://localhost:7070/api/v1/realtime/channels \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"name":"room","publish":"auth","subscribe":"public"}'
```

**Subscribe and listen**

```bash
curl -N "http://localhost:7070/api/v1/realtime?topics=ch:room"
```

**Publish**

```bash
curl -X POST http://localhost:7070/api/v1/realtime/channels/room \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"data":{"text":"hello"}}'
```

SSE listeners receive `event: message`. WebSocket clients send:

```json
{ "type": "channel.create", "name": "room", "publish": "auth", "subscribe": "public" }
{ "type": "channel.publish", "topic": "ch:room", "data": { "text": "hello" } }
{ "type": "channel.delete", "topic": "ch:room" }
```

---

## Admin Dashboard

The MantisBase Admin Dashboard is a comprehensive web-based interface accessible at `/mb` (e.g., `http://localhost:7070/mb`). It provides a visual alternative to the REST API for managing your backend.

### Dashboard Features

#### MbEntity Management
- **Browse Entities** - View all entities (tables) in your database
- **View Records** - Browse, search, and filter records in any entity
- **Create Records** - Add new records through intuitive forms
- **Edit Records** - Update existing records inline
- **Delete Records** - Remove records with confirmation

#### Schema Management
- **Schema Builder** - Create and configure entity schemas visually
- **Field Management** - Add, edit, and remove fields with type selection
- **Access Rules Configuration** - Set up access control rules with a user-friendly interface
- **Foreign Key Setup** - Configure relationships between entities
- **View MbEntity Support** - Create and manage SQL view entities

#### Data Exploration
- **Search & Filter** - Filter records with equality, range, `in`, `like`, and null checks
- **Pagination** - Cursor pagination with `limit`, `after`, and `sort`
- **Real-time Updates** - The open table refreshes on insert, update, and delete

#### User Management
- **Authentication Entities** - Manage auth-type entities
- **User Accounts** - View and manage user accounts
- **Admin Accounts** - Manage admin users

#### System Management
- **Logs Viewer** - Access system logs directly from the dashboard
- **Health Status** - Monitor system health
- **Configuration** - View and manage system settings, including SMTP credentials at `/mb/settings/smtp`

### Accessing the Dashboard

1. **Create an Admin Account** (if not already created):
   ```bash
   ./mantisbase admins --add admin@example.com your_password
   ```

2. **Navigate to Dashboard**:
   ```
   http://localhost:7070/mb
   ```

3. **Login** with your admin credentials

### Dashboard Requirements

- **Admin Authentication Required** - Only users authenticated as admins can access the dashboard
- **Modern Browser** - Works best with Chrome, Firefox, Safari, or Edge (latest versions)
- **JavaScript Enabled** - The dashboard requires JavaScript to function

---
