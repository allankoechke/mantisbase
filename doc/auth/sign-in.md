---
title: Sign-in and tokens
description: Sign in with a password, then use, refresh, verify, and revoke tokens.
group: auth
order: 140
label: Sign-in and tokens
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

## Using Tokens

After receiving a token from the login endpoint, include it in all subsequent API requests:

```
Authorization: Bearer <token>
```

JWTs and API keys both use the same header. API keys are prefixed with `mb_sk_` and are validated by the same auth middleware as JWTs.

The token contains user information (id, entity) and is validated automatically by the `getAuthToken()` middleware on all endpoints.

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

## Token Expiration

User tokens expire after 24 hours (`sessionTimeout`, default `86400`). Admin tokens expire after 1 hour (`adminSessionTimeout`, default `3600`). Use the refresh endpoint to extend token validity without requiring the user to log in again.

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
