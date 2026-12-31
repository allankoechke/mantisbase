---
title: Authentication
description: How users sign in and how requests carry credentials.
group: auth
order: 130
label: Overview
---

MantisBase provides authentication endpoints scoped to auth-type entities. Each auth entity exposes login, refresh, and logout under `/api/v1/auth/<entity>/`. A global token verification endpoint is available at `/api/v1/auth/verify`.

Admin authentication uses `/api/v1/sys/admins/` instead.

### HTTP status codes

| Code | Meaning |
|------|---------|
| `401 Unauthorized` | Missing, invalid, or expired credentials |
| `403 Forbidden` | Authenticated, but not allowed to perform the action (for example, a regular user token on an admin-only route) |

---

## Base URL

```
http://localhost:7070/api/v1/auth/<entity>/
```

`<entity>` must be a registered entity that is:

- Type `auth`
- Not a system entity (e.g. not `mb_admins`)
- API-enabled (`has_api: true`)

If the entity is missing or does not meet these requirements, the route returns **404 Route Not Found**.

---

## Authentication Endpoints

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/auth/verify` | Check whether the current JWT or API key is still valid |
| POST | `/api/v1/auth/<entity>/login` | Authenticate user and get token |
| POST | `/api/v1/auth/<entity>/otp/request` | Email a one-time sign-in code |
| POST | `/api/v1/auth/<entity>/otp/login` | Sign in with an emailed code |
| POST | `/api/v1/auth/<entity>/verify-email/request` | Email an address-verification link |
| POST | `/api/v1/auth/<entity>/verify-email` | Confirm an address with the link token |
| GET | `/api/v1/auth/<entity>/verify-email?token=` | Confirm an address from the email link |
| POST | `/api/v1/auth/<entity>/password-reset/request` | Email a password-reset link |
| POST | `/api/v1/auth/<entity>/password-reset` | Set a new password with the link token |
| GET | `/api/v1/auth/<entity>/password-reset?token=` | HTML form to choose a new password |
| POST | `/api/v1/auth/<entity>/refresh` | Refresh an existing token |
| POST | `/api/v1/auth/<entity>/logout` | Logout (invalidate token) |

For admin authentication and initial setup, see [System Endpoints – Admin Accounts](sys.md#admin-accounts) (`/api/v1/sys/admins/`).

---

## Login methods

Each auth entity has three login methods. Password login is enabled by default. Email sign-in codes and OAuth are disabled until an admin enables them. Login routes return **403** while a method is disabled.

| Method | Schema field | Default | Routes |
|--------|--------------|---------|--------|
| Email and password | `auth.password` | `true` | `POST /api/v1/auth/<entity>/login` |
| Email sign-in code | `auth.otp` | `false` | `POST /api/v1/auth/<entity>/otp/request` and `/otp/login` |
| OAuth | `auth.oauth` | `false` | `/api/v1/auth/<entity>/oauth/authorize`, `/callback`, `/link`, `/providers` |
| Require a verified email | `auth.requireEmailVerification` | `false` | Password, OTP, and OAuth login |

Read the current flags without an admin token:

```bash
curl http://localhost:7070/api/v1/auth/users/methods
```

```json
{
  "status": 200,
  "data": {
    "password": true,
    "otp": false,
    "oauth": false,
    "requireEmailVerification": false
  },
  "error": ""
}
```

Change them with an admin token. Schema routes are admin-only. A patch merges the fields you send, so the example below turns on OTP and leaves password and OAuth as they are:

```bash
curl -X PATCH http://localhost:7070/api/v1/schemas/users \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{"auth": {"otp": true}}'
```

Existing sessions keep working after a method is turned off. New logins for that method are rejected.

When `requireEmailVerification` is **true**, password login, email-code login, and OAuth login return **403** `Verify your email before signing in.` until `email_verified` is true. Sessions that are already signed in keep working. The flag defaults to **false**, so existing deployments keep the current login behavior until an admin turns it on.

---

## Email verification

Auth tables store a system field `email_verified` (boolean, default `false`). New auth entities include it. Tables created before this field existed gain the column on startup; existing rows are unverified. Admin accounts (`mb_admins`) do not have the field.

Clients cannot set `email_verified` on create or update. An admin can set it with `PATCH /api/v1/entities/<entity>/<id>`. Changing the account email clears the flag unless that same admin request sets it.

When SMTP is configured, creating an account emails a verification link. The link is `{siteDomain}/api/v1/auth/<entity>/verify-email?token=...`, expires after **24 hours**, and works once. Set `siteDomain` so the link points at this server. If SMTP is not configured, registration still succeeds and no message is sent.

Request another link:

```bash
curl -X POST http://localhost:7070/api/v1/auth/users/verify-email/request \
  -H "Content-Type: application/json" \
  -d '{"email": "user@example.com"}'
```

```json
{ "status": 200, "data": { "sent": true }, "error": "" }
```

The response is the same when no account uses that email, and no message is sent. An address that is already verified also returns `sent: true` without a new message. SMTP must be configured, otherwise the response is **400** `Email service not configured. Set SMTP settings first.`

Opening the link in a browser returns a short HTML page. A client can confirm the same token with JSON:

```bash
curl -X POST http://localhost:7070/api/v1/auth/users/verify-email \
  -H "Content-Type: application/json" \
  -d '{"token": "<token from the email>"}'
```

```json
{ "status": 200, "data": { "verified": true }, "error": "" }
```

A missing, used, or expired token returns **400** `Invalid or expired verification link.`

OAuth login marks `email_verified` when the provider asserts `email_verified`. Otherwise, and when SMTP is configured, a verification link is sent for that account.

---

## Password reset

Request a reset link for an account email. SMTP and `siteDomain` are required. The link is `{siteDomain}/api/v1/auth/<entity>/password-reset?token=...`, expires after **1 hour**, and works once.

```bash
curl -X POST http://localhost:7070/api/v1/auth/users/password-reset/request \
  -H "Content-Type: application/json" \
  -d '{"email": "user@example.com"}'
```

```json
{ "status": 200, "data": { "sent": true }, "error": "" }
```

The response is the same when no account uses that email, and no message is sent. Opening the link in a browser shows a form to choose a new password. A client can also complete the reset with JSON:

```bash
curl -X POST http://localhost:7070/api/v1/auth/users/password-reset \
  -H "Content-Type: application/json" \
  -d '{"token": "<token from the email>", "password": "new-secure-password"}'
```

```json
{ "status": 200, "data": { "reset": true }, "error": "" }
```

Passwords must be at least 8 characters with no whitespace. A successful reset invalidates existing sessions for that account. A missing, used, or expired token returns **400** `Invalid or expired password reset link.`

---

## Login

Authenticate a user and receive a JWT token.

> ⚠️ **Rate Limiting**: Login is rate-limited to **5 attempts per minute per IP address** to prevent brute force attacks. If you exceed this limit, you'll receive a `429 Too Many Requests` response with a `Retry-After` header indicating when you can try again.

**Endpoint:** `POST /api/v1/auth/<entity>/login`

**Request Body:**
```json
{
  "identity": "user@example.com",
  "password": "userpassword"
}
```

**Request Fields:**
- `identity` (required): User identifier — email address or user ID
- `password` (required): User's password

The target entity is taken from the URL path, not the request body.

**Response (Success - 200):**
```json
{
  "status": 200,
  "data": {
    "token": "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9...",
    "user": {
      "id": "123456",
      "email": "user@example.com",
      "name": "John Doe"
    }
  },
  "error": ""
}
```

**Response (Error - 404):**
```json
{
  "status": 404,
  "data": {},
  "error": "No user found for given `identity`, `password` & `entity` combination."
}
```

**Response (Rate Limited - 429):**
```json
{
  "status": 429,
  "data": {},
  "error": "Rate limit exceeded. Maximum 5 requests per 60 seconds. Retry after 45 seconds."
}
```

The rate limit response includes these headers:
- `X-RateLimit-Limit`: Maximum requests allowed (5)
- `X-RateLimit-Remaining`: Remaining requests in window (0 when rate limited)
- `X-RateLimit-Reset`: Unix timestamp when the window resets
- `Retry-After`: Seconds to wait before retrying

**Examples:**

Login with email:
```bash
curl -X POST http://localhost:7070/api/v1/auth/users/login \
  -H "Content-Type: application/json" \
  -d '{
    "identity": "user@example.com",
    "password": "userpassword"
  }'
```

Login with user ID:
```bash
curl -X POST http://localhost:7070/api/v1/auth/users/login \
  -H "Content-Type: application/json" \
  -d '{
    "identity": "019b292a-e145-7000-813b-c9f528364a2b",
    "password": "userpassword"
  }'
```

---

## Email sign-in code

Sign in with an email address and a one-time code. No password is required. This also works for accounts that have no password, such as OAuth-only users.

An admin must set `auth.otp` to `true` on the entity first. Until then the OTP routes return **403**.

SMTP must already be configured under application settings. If it is not, the request returns **400**:

```json
{
  "status": 400,
  "data": {},
  "error": "Email service not configured. Set SMTP settings first."
}
```

The code is 6 digits, expires after **10 minutes**, and allows **5** attempts. Requesting a new code replaces the previous one after the email is sent. Each code can be used once.

> ⚠️ **Rate limiting**: Both OTP routes use the same limit as password login (**5 attempts per minute per IP**). Outbound mail is also limited to **3 messages per hour** for each recipient.

### Request a code

**Endpoint:** `POST /api/v1/auth/<entity>/otp/request`

**Request Body:**
```json
{
  "email": "user@example.com"
}
```

**Response (Success - 200):**
```json
{
  "status": 200,
  "data": {
    "sent": true
  },
  "error": ""
}
```

The response is the same when no account uses that email, and no message is sent in that case. Delivery errors are returned only when a message was attempted.

**Example:**
```bash
curl -X POST http://localhost:7070/api/v1/auth/users/otp/request \
  -H "Content-Type: application/json" \
  -d '{"email": "user@example.com"}'
```

### Sign in with the code

**Endpoint:** `POST /api/v1/auth/<entity>/otp/login`

**Request Body:**
```json
{
  "email": "user@example.com",
  "otp": "483920"
}
```

**Response (Success - 200):** Same shape as [password login](#login): `data.token`, `data.user`, and an HttpOnly `mb_token` cookie.

**Response (Error - 401):**
```json
{
  "status": 401,
  "data": {},
  "error": "Invalid or expired sign-in code."
}
```

A code that is not 6 digits returns **400** with `"Sign-in code must be a 6-digit number."`

**Example:**
```bash
curl -X POST http://localhost:7070/api/v1/auth/users/otp/login \
  -H "Content-Type: application/json" \
  -d '{
    "email": "user@example.com",
    "otp": "483920"
  }'
```

---

## Refresh Token

Refresh an existing JWT token to extend its validity.

**Endpoint:** `POST /api/v1/auth/<entity>/refresh`

**Request Headers:**
```
Authorization: Bearer <existing_token>
```

**Response (Success - 200):**
```json
{
  "status": 200,
  "data": {
    "token": "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9...",
    "user": {
      "id": "123456",
      "email": "user@example.com"
    }
  },
  "error": ""
}
```

**Example:**
```bash
curl -X POST http://localhost:7070/api/v1/auth/users/refresh \
  -H "Authorization: Bearer <existing_token>"
```

---

## Logout

Logout and invalidate the current token.

**Endpoint:** `POST /api/v1/auth/<entity>/logout`

**Request Headers:**
```
Authorization: Bearer <token>
```

**Response (Success - 200):**
```json
{
  "status": 200,
  "data": {
    "logged_out": true
  },
  "error": ""
}
```

**Example:**
```bash
curl -X POST http://localhost:7070/api/v1/auth/users/logout \
  -H "Authorization: Bearer <token>"
```

---

## Verify Token

Check whether the current JWT or API key is still valid without performing a refresh or logout. Useful for client-side session checks and keeping UI auth state in sync.

> ⚠️ **Rate Limiting**: Verify is rate-limited to **5 requests per minute per IP address**. If you exceed this limit, you'll receive a `429 Too Many Requests` response.

**Endpoint:** `GET /api/v1/auth/verify`

This route is not entity-scoped. It accepts any valid entity user JWT or `mb_sk_...` API key via the standard `Authorization` header.

**Request Headers:**
```
Authorization: Bearer <token>
```

**Response (Success - 200):**
```json
{
  "status": 200,
  "data": {
    "status": "OK"
  },
  "error": ""
}
```

**Response (Missing token - 401):**
```json
{
  "status": 401,
  "data": {},
  "error": "Missing or invalid auth token"
}
```

**Response (Invalid or expired token - 401):**
```json
{
  "status": 401,
  "data": {},
  "error": "Token Verification Error"
}
```

The `error` field may contain a more specific message when token verification fails (for example, an expired JWT).

**Examples:**

Verify a JWT:
```bash
curl http://localhost:7070/api/v1/auth/verify \
  -H "Authorization: Bearer <token>"
```

Verify an API key:
```bash
curl http://localhost:7070/api/v1/auth/verify \
  -H "Authorization: Bearer mb_sk_..."
```

---

## Admin Setup and Authentication

Admin account setup and admin-only authentication use the `/api/v1/sys/admins/` namespace. See [System Endpoints – Admin Accounts](sys.md#admin-accounts) in the API reference.

**Initial setup:** `POST /api/v1/sys/admins/setup` (only when no admin accounts exist)

**Admin login:** `POST /api/v1/sys/admins/login`

---

## Using Tokens

After receiving a token from the login endpoint, include it in all subsequent API requests:

```
Authorization: Bearer <token>
```

JWTs and API keys both use the same header. API keys are prefixed with `mb_sk_` and are validated by the same auth middleware as JWTs.

The token contains user information (id, entity) and is validated automatically by the `getAuthToken()` middleware on all endpoints.

---

## API Keys

Long-lived API keys complement short-lived JWTs. Keys are scoped to an auth entity and user, stored hashed server-side, and shown **once** at creation.

### Authentication

Send the raw key in the standard Authorization header:

```
Authorization: Bearer mb_sk_<secret>
```

The middleware resolves the key, hydrates the user record, and sets the same `auth` / `verification` request attributes as a JWT login. If the owning user or admin has been deleted, the key is rejected.

A key never grants more access than its owner. Entity access rules still apply after the key is accepted.

### MbEntity user endpoints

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

### Admin endpoints

| Method | Endpoint | Description |
|--------|----------|-------------|
| POST | `/api/v1/sys/api-keys` | Create admin API key. Optional `user_id` attaches the key to that admin; otherwise it uses the signed-in admin. |
| GET | `/api/v1/sys/api-keys` | List admin keys |
| DELETE | `/api/v1/sys/api-keys/:id` | Revoke admin key |

Admin routes require admin JWT authentication.

### C++ API

```cpp
auto app = MantisBase::create();
auto& keys = app->auth().apiKey();
auto created = keys.create("users", user_id, "Desktop client");
// created["key"] — store securely; not returned again on list()
```

---

## OAuth

OAuth 2.0 / OIDC login and account linking for auth-type entities. Preset providers (`google`, `github`, `discord`, `microsoft`) are seeded at startup; admins configure client credentials and enable providers per entity.

### Configuration

OAuth requires a dedicated encryption key for client secrets at rest:

| Variable | Required | Description |
|----------|----------|-------------|
| `MB_OAUTH_ENCRYPTION_KEY` | **Yes, when OAuth is used** | At least 32 characters. Encrypts provider client secrets in the database. Does **not** fall back to `MB_JWT_SECRET`. |

Set this in your environment or `.env` before enabling OAuth providers. See [Docker Guide](docker.md#configuration).

On callback, MantisBase exchanges the authorization code and **verifies the provider ID token signature** via the provider JWKS before trusting claims (`sub`, `email`, etc.).

`POST /api/v1/auth/<entity>/oauth/link/:provider` takes `{ "code", "state" }` from the authorize flow and attaches that identity to the signed-in user. It returns **409** when the identity already belongs to another user, and **403** when the caller is not a user of `<entity>`.

### User-facing routes

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/auth/<entity>/oauth/authorize/:provider` | Redirect to provider (PKCE) |
| GET | `/api/v1/auth/<entity>/oauth/callback/:provider` | OAuth callback; returns JWT on success |
| POST | `/api/v1/auth/<entity>/oauth/link/:provider` | Link provider to logged-in user |
| DELETE | `/api/v1/auth/<entity>/oauth/link/:provider` | Unlink provider |
| GET | `/api/v1/auth/<entity>/oauth/accounts` | List linked accounts |
| GET | `/api/v1/auth/<entity>/oauth/providers` | Providers enabled for entity |

**Start login (browser redirect):**

```bash
curl -L "http://localhost:7070/api/v1/auth/users/oauth/authorize/google?redirect_uri=http://localhost:3000/callback"
```

### Admin provider management

| Method | Endpoint | Description |
|--------|----------|-------------|
| POST | `/api/v1/sys/oauth/providers` | Add provider (`name`, `client_id`, `client_secret`) |
| GET | `/api/v1/sys/oauth/providers` | List providers |
| PATCH | `/api/v1/sys/oauth/providers/:id` | Update provider |
| DELETE | `/api/v1/sys/oauth/providers/:id` | Remove provider |
| POST | `/api/v1/sys/oauth/entity-config` | Enable provider for entity |
| DELETE | `/api/v1/sys/oauth/entity-config` | Disable provider for entity |

**Enable provider for an entity:**

```bash
curl -X POST http://localhost:7070/api/v1/sys/oauth/entity-config \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{"entity_name": "users", "provider_id": "<provider_uuid>"}'
```

### C++ API

```cpp
auto app = MantisBase::create();
auto& oauth = app->auth().oauth();
oauth.addProvider({{"name", "google"}, {"client_id", "..."}, {"client_secret", "..."}});
oauth.enableProviderForEntity("users", provider_id);
auto url = oauth.buildAuthorizeUrl("users", "google", redirect_uri);
```

---

## Token Expiration

User tokens expire after 24 hours (`sessionTimeout`, default `86400`). Admin tokens expire after 1 hour (`adminSessionTimeout`, default `3600`). Use the refresh endpoint to extend token validity without requiring the user to log in again.

---

## Request auth context

After authentication middleware runs, each request carries an `auth` object:

| Field | Values | Description |
|-------|--------|-------------|
| `type` | `guest`, `user`, `admin` | Role derived from the auth entity (`mb_admins` → `admin`) |
| `mode` | `none`, `api`, `jwt` | How the credential was presented |
| `entity` | string | MbAuth entity table name |
| `id` | string | Authenticated user id |
| `user` | object | Hydrated user record (password omitted) |

Admin users (`type: admin`) short-circuit all entity access rules. See [Access Rules](rules.md) for rule modes and the optional `entity` filter on `auth` mode.

---

## Summary

The authentication API provides JWT login (password or email one-time code), token verification (`GET /api/v1/auth/verify`), long-lived API keys (`mb_sk_...`), and OAuth for auth-type entities. All credential types use `Authorization: Bearer ...` and are validated before entity access rules run. Admin-only routes under `/api/v1/sys/` manage providers and system API keys.
