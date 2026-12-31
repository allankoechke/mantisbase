---
title: OAuth
description: Let users sign in with an external identity provider.
group: auth
order: 180
label: OAuth
---

OAuth 2.0 / OIDC login and account linking for auth-type entities. Preset providers (`google`, `github`, `discord`, `microsoft`) are seeded at startup; admins configure client credentials and enable providers per entity.

## Configuration

OAuth requires a dedicated encryption key for client secrets at rest:

| Variable | Required | Description |
|----------|----------|-------------|
| `MB_OAUTH_ENCRYPTION_KEY` | **Yes, when OAuth is used** | At least 32 characters. Encrypts provider client secrets in the database. Does **not** fall back to `MB_JWT_SECRET`. |

Set this in your environment or `.env` before enabling OAuth providers. See [Docker Guide](../docker.md#configuration).

On callback, MantisBase exchanges the authorization code and **verifies the provider ID token signature** via the provider JWKS before trusting claims (`sub`, `email`, etc.).

`POST /api/v1/auth/<entity>/oauth/link/:provider` takes `{ "code", "state" }` from the authorize flow and attaches that identity to the signed-in user. It returns **409** when the identity already belongs to another user, and **403** when the caller is not a user of `<entity>`.

## User-facing routes

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/auth/<entity>/oauth/authorize/:provider` | Redirect to provider (PKCE) |
| GET | `/api/v1/auth/<entity>/oauth/callback/:provider` | OAuth callback; returns JWT on success |
| POST | `/api/v1/auth/<entity>/oauth/link/:provider` | Link provider to logged-in user |
| DELETE | `/api/v1/auth/<entity>/oauth/link/:provider` | Unlink provider |
| GET | `/api/v1/auth/<entity>/oauth/accounts` | List linked accounts |
| GET | `/api/v1/auth/<entity>/oauth/providers` | Providers enabled for entity |

**Start login (browser redirect):**

<!-- tabs -->

**curl**

```bash
curl -L "http://localhost:7070/api/v1/auth/users/oauth/authorize/google?redirect_uri=http://localhost:3000/callback"
```

**JavaScript**

```js
const url = mb.auth("users").oauthAuthorizeUrl("google", "http://localhost:3000/callback");
```

**Python**

```python
url = mb.auth("users").oauth_authorize_url("google", "http://localhost:3000/callback")
```

**Go**

```go
authURL := c.OAuthAuthorizeURL("users", "google", "http://localhost:3000/callback")
```

**C++**

```cpp
auto url = mb.oauthAuthorizeUrl("users", "google", "http://localhost:3000/callback");
```

<!-- /tabs -->

## Admin provider management

| Method | Endpoint | Description |
|--------|----------|-------------|
| POST | `/api/v1/sys/oauth/providers` | Add provider (`name`, `client_id`, `client_secret`) |
| GET | `/api/v1/sys/oauth/providers` | List providers |
| PATCH | `/api/v1/sys/oauth/providers/:id` | Update provider |
| DELETE | `/api/v1/sys/oauth/providers/:id` | Remove provider |
| POST | `/api/v1/sys/oauth/entity-config` | Enable provider for entity |
| DELETE | `/api/v1/sys/oauth/entity-config` | Disable provider for entity |

**Enable provider for an entity:**

<!-- tabs -->

**curl**

```bash
curl -X POST http://localhost:7070/api/v1/sys/oauth/entity-config \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{"entity_name": "users", "provider_id": "<provider_uuid>"}'
```

**JavaScript**

```js
await mb.sys.enableEntityOauth({ entity_name: "users", provider_id: "<provider_uuid>" });
```

**Python**

```python
mb.sys.enable_entity_oauth({"entity_name": "users", "provider_id": "<provider_uuid>"})
```

**Go**

```go
_, err := c.EnableEntityOAuth(ctx, map[string]any{"entity_name": "users", "provider_id": "<provider_uuid>"})
```

**C++**

```cpp
mb.enableEntityOAuth({{"entity_name", "users"}, {"provider_id", "<provider_uuid>"}});
```

<!-- /tabs -->

## C++ API

Embedded apps manage OAuth through [`MbOAuthMgr`](cpp:mb::MbOAuthMgr).

```cpp
auto app = MantisBase::create();
auto& oauth = app->auth().oauth();
oauth.addProvider({{"name", "google"}, {"client_id", "..."}, {"client_secret", "..."}});
oauth.enableProviderForEntity("users", provider_id);
auto url = oauth.buildAuthorizeUrl("users", "google", redirect_uri);
```
