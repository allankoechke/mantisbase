---
title: Authentication
description: How users sign in and how requests carry credentials.
group: auth
order: 130
label: Overview
---

MantisBase provides authentication endpoints scoped to auth-type entities. Each auth entity exposes login, refresh, and logout under `/api/v1/auth/<entity>/`. A global token verification endpoint is available at `/api/v1/auth/verify`.

Admin authentication uses `/api/v1/sys/admins/` instead.

## In this section

- [Sign-in and tokens](auth/sign-in.md): Sign in with a password, then use, refresh, verify, and revoke tokens.
- [Email sign-in codes](auth/email-code.md): Sign users in with a one-time code sent by email.
- [Email verification and password reset](auth/verification.md): Verify email addresses and let users reset a forgotten password.
- [API keys](auth/api-keys.md): Create long-lived keys for scripts and services.
- [OAuth](auth/oauth.md): Let users sign in with an external identity provider.

## HTTP status codes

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

<!-- tabs -->

**curl**

```bash
curl http://localhost:7070/api/v1/auth/users/methods
```

**JavaScript**

```js
const methods = await mb.auth("users").methods();
```

**Python**

```python
methods = mb.auth("users").methods()
```

**Go**

```go
methods, err := c.AuthMethods(ctx, "users")
```

**C++**

```cpp
auto methods = mb.authMethods("users");
```

<!-- /tabs -->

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

<!-- tabs -->

**curl**

```bash
curl -X PATCH http://localhost:7070/api/v1/schemas/users \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{"auth": {"otp": true}}'
```

**JavaScript**

```js
await mb.schemas.update("users", { auth: { otp: true } });
```

**Python**

```python
mb.schemas.update("users", {"auth": {"otp": True}})
```

**Go**

```go
_, err := c.UpdateSchema(ctx, "users", map[string]any{"auth": map[string]any{"otp": true}})
```

**C++**

```cpp
mb.updateSchema("users", {{"auth", {{"otp", true}}}});
```

<!-- /tabs -->

Existing sessions keep working after a method is turned off. New logins for that method are rejected.

When `requireEmailVerification` is **true**, password login, email-code login, and OAuth login return **403** `Verify your email before signing in.` until `email_verified` is true. Sessions that are already signed in keep working. The flag defaults to **false**, so existing deployments keep the current login behavior until an admin turns it on.

---

## Admin Setup and Authentication

Admin account setup and admin-only authentication use the `/api/v1/sys/admins/` namespace. See [System Endpoints – Admin Accounts](sys.md#admin-accounts) in the API reference.

**Initial setup:** `POST /api/v1/sys/admins/setup` (only when no admin accounts exist)

**Admin login:** `POST /api/v1/sys/admins/login`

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
