---
title: Email sign-in codes
description: Sign users in with a one-time code sent by email.
group: auth
order: 150
label: Email sign-in codes
---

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

## Request a code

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
<!-- tabs -->

**curl**

```bash
curl -X POST http://localhost:7070/api/v1/auth/users/otp/request \
  -H "Content-Type: application/json" \
  -d '{"email": "user@example.com"}'
```

**JavaScript**

```js
await mb.auth("users").requestOtp("user@example.com");
```

**Python**

```python
mb.auth("users").request_otp("user@example.com")
```

**Go**

```go
_, err := c.RequestOTP(ctx, "users", "user@example.com")
```

**C++**

```cpp
mb.requestOtp("users", "user@example.com");
```

<!-- /tabs -->

## Sign in with the code

**Endpoint:** `POST /api/v1/auth/<entity>/otp/login`

**Request Body:**
```json
{
  "email": "user@example.com",
  "otp": "483920"
}
```

**Response (Success - 200):** Same shape as [password login](sign-in.md#login): `data.token`, `data.user`, and an HttpOnly `mb_token` cookie.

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
<!-- tabs -->

**curl**

```bash
curl -X POST http://localhost:7070/api/v1/auth/users/otp/login \
  -H "Content-Type: application/json" \
  -d '{
    "email": "user@example.com",
    "otp": "483920"
  }'
```

**JavaScript**

```js
const session = await mb.auth("users").loginWithOtp("user@example.com", "483920");
```

**Python**

```python
session = mb.auth("users").login_with_otp("user@example.com", "483920")
```

**Go**

```go
session, err := c.LoginOTP(ctx, "users", "user@example.com", "483920")
```

**C++**

```cpp
auto session = mb.loginOtp("users", "user@example.com", "483920");
```

<!-- /tabs -->
