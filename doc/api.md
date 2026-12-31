---
title: REST API
description: Base URL, namespaces, entity endpoints, and status codes.
group: rest
order: 100
label: Overview
---

MantisBase REST APIs. This page is the index: entity CRUD, auth notes, middleware, and custom routes. Focused pages cover the rest.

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

Entity routes evaluate that entity's access rules. A `public` rule allows guests. `auth`, `custom`, and admin-only (empty mode) need a valid JWT or API key in `Authorization: Bearer <token>`. Tables with `"has_api": false` have no entity REST routes.

See [Authentication API](auth.md).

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
| `requireExprEval(expr)` | Custom expression gate on a route | Evaluates an mbs expression with the `@auth` / `@req` context; **403** `"Access denied!"` when the expression is false (no upfront auth requirement) |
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

See [Docker environment variables](docker.md#configuration) for production flags.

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
}, {requireExprEval("@auth.id != null && @auth.user.email_verified == true")});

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
    requireExprEval("(@req.body.priority ?? 10) <= 5")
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

## File Handling

Files uploaded via multipart/form-data are stored and served at `GET /api/v1/files/<entity>/<filename>`. Multipart updates keep omitted file fields. `field+` appends and `field-` removes stored names. See [File Handling](files.md).

---

## Admin Dashboard

The MantisBase Admin Dashboard is a comprehensive web-based interface accessible at `/mb` (e.g., `http://localhost:7070/mb`). It provides a visual alternative to the REST API for managing your backend.

### Dashboard Features

#### MbEntity Management
- **Browse Entities** - View all entities (tables) in your database. Entities with `has_api: false` are marked in the list.
- **View Records** - Browse records in any entity and open a record detail drawer with expanded relations and opt-in secret reveal
- **Create Records** - Add new records through forms that apply defaults, constraints, and validators
- **Edit Records** - Update existing records, sending only the fields that changed
- **Delete Records** - Remove records with confirmation
- **Batch Operations** - Edit or delete selected records and import records from JSON through the batch API

#### Schema Management
- **Schema Builder** - Create and configure entity schemas visually, rename entities, and toggle `has_api`
- **Field Management** - Add, edit, and remove fields with types, constraints, validators, and file options
- **Indexes** - Define and change indexes, including unique indexes
- **Access Rules Configuration** - Set up access control rules with a user-friendly interface
- **Foreign Key Setup** - Configure relationships between entities, including update and delete policies
- **View MbEntity Support** - Create and manage SQL view entities

#### Data Exploration
- **Search & Filter** - Combine filter conditions with equality, range, `in`, `like`, and null checks
- **Sorting & Projection** - Sort by up to 5 columns and choose which columns to load
- **Expand** - Show related records for foreign-key columns
- **Pagination** - Cursor pagination with a configurable page size
- **Real-time Updates** - The open table refreshes on insert, update, and delete
- **API Docs** - Each entity has a generated reference with SDK and curl examples, parameters, and sample responses for its queries, batch writes, files, realtime topics, and enabled auth routes

#### Files
- **Record Files** - Upload, preview, append, remove, and replace files on records
- **Per-file Rules** - Override `get`, `update`, and `delete` rules for a single file
- **Custom Files** - Upload, list, secure, and delete custom files at `/mb/files`

#### User Management
- **Authentication Entities** - Manage auth-type entities and their login methods
- **User Accounts** - View and manage user accounts and send verification and password-reset emails
- **Admin Accounts** - Manage admin users
- **API Keys** - Create and revoke admin and user API keys with expiry and permissions
- **OAuth** - Configure OAuth providers and enable them per entity

#### System Management
- **Realtime** - Manage channels and inspect live events over SSE or WebSocket at `/mb/realtime`
- **Metrics** - View request, latency, and database metrics at `/mb/metrics` when metrics are enabled
- **Logs Viewer** - Filter system logs by level and time and inspect their details
- **Health Status** - Monitor system health
- **Configuration** - View and manage system settings, including SMTP credentials at `/mb/settings/smtp`
- **Backups & Updates** - Create backups and check for or apply server updates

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

### Demo Mode

Set `MB_DEMO=1` to run the dashboard as a public demo. The dashboard then shows a banner with the demo credentials `admin@example.com` and `test12345`, each with a copy button, and prefills the login form. After login, the banner tells visitors that demo site data is reset every 30 minutes. MantisBase does not perform that reset, so schedule it separately. The flag only changes the dashboard, so create the matching admin account first:

```bash
./mantisbase admins --add admin@example.com test12345
MB_DEMO=1 MB_DISABLE_ADMIN_MUTATIONS=1 MB_DISABLE_CONFIG_MUTATIONS=1 ./mantisbase serve
```

`MB_DISABLE_ADMIN_MUTATIONS` and `MB_DISABLE_CONFIG_MUTATIONS` keep visitors from changing the demo admin or the server settings.

### Dashboard Requirements

- **Admin Authentication Required** - Only users authenticated as admins can access the dashboard
- **Modern Browser** - Works best with Chrome, Firefox, Safari, or Edge (latest versions)
- **JavaScript Enabled** - The dashboard requires JavaScript to function

---
