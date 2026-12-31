---
title: API keys
description: Create long-lived keys for scripts and services.
group: auth
order: 170
label: API keys
---

Long-lived API keys complement short-lived JWTs. Keys are scoped to an auth entity and user, stored hashed server-side, and shown **once** at creation.

## Authentication

Send the raw key in the standard Authorization header:

```
Authorization: Bearer mb_sk_<secret>
```

The middleware resolves the key, hydrates the user record, and sets the same `auth` / `verification` request attributes as a JWT login. If the owning user or admin has been deleted, the key is rejected.

A key never grants more access than its owner. Entity access rules still apply after the key is accepted.

## MbEntity user endpoints

Requires an authenticated session for the same auth entity (JWT from login) or an admin session.

| Method | Endpoint | Description |
|--------|----------|-------------|
| POST | `/api/v1/auth/<entity>/api-keys` | Create a key (returns one-time `key`) |
| GET | `/api/v1/auth/<entity>/api-keys` | List keys (metadata only) |
| DELETE | `/api/v1/auth/<entity>/api-keys/:id` | Revoke a key |

Users manage only their own keys. Passing another user's `user_id` returns **403**.

Admins can manage every key of the entity:

- `GET /api/v1/auth/<entity>/api-keys` lists all keys for that entity. Add `?user_id=<id>` to list one user's keys.
- `POST /api/v1/auth/<entity>/api-keys` requires `user_id` in the body. A missing `user_id` returns **400**, and an unknown user returns **404**.
- `DELETE /api/v1/auth/<entity>/api-keys/:id` revokes any key of that entity.

**Create request body:**

```json
{
  "label": "Mobile app",
  "permissions": [],
  "expires_at": ""
}
```

`expires_at` is a UTC timestamp in `YYYY-MM-DD HH:MM:SS` format. Leave it empty for a key that never expires.

`permissions` is an array of capability strings. An empty array, or `["*"]`, keeps the owner's full access. Any other list only allows the named capabilities. Unknown values return **400**. A valid key that lacks the capability for a route returns **403**.

| Permission | Allows |
|------------|--------|
| `entities:<name>:list` | `GET /api/v1/entities/<name>` |
| `entities:<name>:get` | `GET /api/v1/entities/<name>/:id` |
| `entities:<name>:add` | Create, including batch create |
| `entities:<name>:update` | Update, including batch update |
| `entities:<name>:delete` | Delete, including batch delete |
| `entities:*:list` | The same action on every entity. `entities:<name>:*` allows every action on one entity. |
| `files:read` | Download files |
| `files:write` | Upload files and change file rules |
| `realtime:subscribe` | SSE and WebSocket |
| `auth:self` | Verify, refresh, logout, and the owner's own auth routes |
| `auth:keys` | List, create, and revoke the owner's API keys |

Admin keys may also use `schemas:read`, `schemas:write`, `sys:logs`, `sys:settings`, `sys:admins`, `sys:oauth`, `sys:backups`, `sys:update`, `sys:keys`, `metrics:read`, and `realtime:channels`. Entity keys cannot be created with those admin permissions.

Login, health, and other unauthenticated routes stay open. Custom script routes require a full-access key.

**Example:**

<!-- tabs -->

**curl**

```bash
# Create (requires JWT for the same entity)
curl -X POST http://localhost:7070/api/v1/auth/users/api-keys \
  -H "Authorization: Bearer <jwt>" \
  -H "Content-Type: application/json" \
  -d '{"label": "CI pipeline"}'

# Create a key for a user as an admin
curl -X POST http://localhost:7070/api/v1/auth/users/api-keys \
  -H "Authorization: Bearer <admin-jwt>" \
  -H "Content-Type: application/json" \
  -d '{"label": "CI pipeline", "user_id": "<user-id>"}'

# Use the returned mb_sk_... key on API calls
curl -H "Authorization: Bearer mb_sk_..." \
  http://localhost:7070/api/v1/entities/posts
```

**JavaScript**

```js
// Create (requires JWT for the same entity)
let key = await mb.auth("users").createApiKey({ label: "CI pipeline" });

// Create a key for a user as an admin
key = await mb.auth("users").createApiKey({ label: "CI pipeline", user_id: "<user-id>" });

// Use the returned mb_sk_... key on API calls
mb.authStore.save("mb_sk_...");
const page = await mb.entity("posts").list();
```

**Python**

```python
# Create (requires JWT for the same entity)
key = mb.auth("users").create_api_key({"label": "CI pipeline"})

# Create a key for a user as an admin
key = mb.auth("users").create_api_key({"label": "CI pipeline", "user_id": "<user-id>"})

# Use the returned mb_sk_... key on API calls
mb.auth_store.save("mb_sk_...")
page = mb.entity("posts").get_list()
```

**Go**

```go
// Create (requires JWT for the same entity)
key, err := c.CreateEntityAPIKey(ctx, "users", map[string]any{"label": "CI pipeline"})

// Create a key for a user as an admin
key, err = c.CreateEntityAPIKey(ctx, "users", map[string]any{"label": "CI pipeline", "user_id": "<user-id>"})

// Use the returned mb_sk_... key on API calls
c.SetToken("mb_sk_...")
page, err := c.List(ctx, "posts", mb.ListOptions{})
```

**C++**

```cpp
// Create (requires JWT for the same entity)
auto key = mb.createEntityApiKey("users", {{"label", "CI pipeline"}});

// Create a key for a user as an admin
key = mb.createEntityApiKey("users", {{"label", "CI pipeline"}, {"user_id", "<user-id>"}});

// Use the returned mb_sk_... key on API calls
mb.setToken("mb_sk_...");
auto page = mb.list("posts");
```

<!-- /tabs -->

## Admin endpoints

| Method | Endpoint | Description |
|--------|----------|-------------|
| POST | `/api/v1/sys/api-keys` | Create admin API key. Optional `user_id` attaches the key to that admin; otherwise it uses the signed-in admin. |
| GET | `/api/v1/sys/api-keys` | List admin keys |
| DELETE | `/api/v1/sys/api-keys/:id` | Revoke admin key |

Admin routes require admin JWT authentication.

## C++ API

Embedded apps manage keys through [`MbApiKeyMgr`](cpp:mb::MbApiKeyMgr).

```cpp
auto app = MantisBase::create();
auto& keys = app->auth().apiKey();
auto created = keys.create("users", user_id, "Desktop client");
// created["key"] — store securely; not returned again on list()
```
