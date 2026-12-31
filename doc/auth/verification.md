---
title: Email verification and password reset
description: Verify email addresses and let users reset a forgotten password.
group: auth
order: 160
label: Verification and password reset
---

## Email verification

Auth tables store a system field `email_verified` (boolean, default `false`). New auth entities include it. Tables created before this field existed gain the column on startup; existing rows are unverified. Admin accounts (`mb_admins`) do not have the field.

Clients cannot set `email_verified` on create or update. An admin can set it with `PATCH /api/v1/entities/<entity>/<id>`. Changing the account email clears the flag unless that same admin request sets it.

When SMTP is configured, creating an account emails a verification link. The link is `{siteDomain}/api/v1/auth/<entity>/verify-email?token=...`, expires after **24 hours**, and works once. Set `siteDomain` so the link points at this server. If SMTP is not configured, registration still succeeds and no message is sent.

Request another link:

<!-- tabs -->

**curl**

```bash
curl -X POST http://localhost:7070/api/v1/auth/users/verify-email/request \
  -H "Content-Type: application/json" \
  -d '{"email": "user@example.com"}'
```

**JavaScript**

```js
await mb.auth("users").requestVerification("user@example.com");
```

**Python**

```python
mb.auth("users").request_verification("user@example.com")
```

**Go**

```go
_, err := c.RequestVerification(ctx, "users", "user@example.com")
```

**C++**

```cpp
mb.requestVerification("users", "user@example.com");
```

<!-- /tabs -->

```json
{ "status": 200, "data": { "sent": true }, "error": "" }
```

The response is the same when no account uses that email, and no message is sent. An address that is already verified also returns `sent: true` without a new message. SMTP must be configured, otherwise the response is **400** `Email service not configured. Set SMTP settings first.`

Opening the link in a browser returns a short HTML page. A client can confirm the same token with JSON:

<!-- tabs -->

**curl**

```bash
curl -X POST http://localhost:7070/api/v1/auth/users/verify-email \
  -H "Content-Type: application/json" \
  -d '{"token": "<token from the email>"}'
```

**JavaScript**

```js
await mb.auth("users").confirmVerification("<token from the email>");
```

**Python**

```python
mb.auth("users").confirm_verification("<token from the email>")
```

**Go**

```go
_, err := c.ConfirmVerification(ctx, "users", "<token from the email>")
```

**C++**

```cpp
mb.confirmVerification("users", "<token from the email>");
```

<!-- /tabs -->

```json
{ "status": 200, "data": { "verified": true }, "error": "" }
```

A missing, used, or expired token returns **400** `Invalid or expired verification link.`

OAuth login marks `email_verified` when the provider asserts `email_verified`. Otherwise, and when SMTP is configured, a verification link is sent for that account.

## Password reset

Request a reset link for an account email. SMTP and `siteDomain` are required. The link is `{siteDomain}/api/v1/auth/<entity>/password-reset?token=...`, expires after **1 hour**, and works once.

<!-- tabs -->

**curl**

```bash
curl -X POST http://localhost:7070/api/v1/auth/users/password-reset/request \
  -H "Content-Type: application/json" \
  -d '{"email": "user@example.com"}'
```

**JavaScript**

```js
await mb.auth("users").requestPasswordReset("user@example.com");
```

**Python**

```python
mb.auth("users").request_password_reset("user@example.com")
```

**Go**

```go
_, err := c.RequestPasswordReset(ctx, "users", "user@example.com")
```

**C++**

```cpp
mb.requestPasswordReset("users", "user@example.com");
```

<!-- /tabs -->

```json
{ "status": 200, "data": { "sent": true }, "error": "" }
```

The response is the same when no account uses that email, and no message is sent. Opening the link in a browser shows a form to choose a new password. A client can also complete the reset with JSON:

<!-- tabs -->

**curl**

```bash
curl -X POST http://localhost:7070/api/v1/auth/users/password-reset \
  -H "Content-Type: application/json" \
  -d '{"token": "<token from the email>", "password": "new-secure-password"}'
```

**JavaScript**

```js
await mb.auth("users").confirmPasswordReset("<token from the email>", "new-secure-password");
```

**Python**

```python
mb.auth("users").confirm_password_reset("<token from the email>", "new-secure-password")
```

**Go**

```go
_, err := c.ConfirmPasswordReset(ctx, "users", "<token from the email>", "new-secure-password")
```

**C++**

```cpp
mb.confirmPasswordReset("users", "<token from the email>", "new-secure-password");
```

<!-- /tabs -->

```json
{ "status": 200, "data": { "reset": true }, "error": "" }
```

Passwords must be at least 8 characters with no whitespace. A successful reset invalidates existing sessions for that account. A missing, used, or expired token returns **400** `Invalid or expired password reset link.`
