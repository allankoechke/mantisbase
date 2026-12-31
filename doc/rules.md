---
title: Access rules
description: Control who can list, read, add, update, and delete records.
group: concepts
order: 60
label: Access rules
---

MantisBase uses a mode-based access control system with optional custom expressions for fine-grained permissions. Each entity schema defines five access rules that control who can perform CRUD operations.

## In this section

- [Rule expressions](rules/expressions.md): Write custom access rules with the expression language.
- [Rule examples](rules/examples.md): Ready-made access rules and how to apply them.
- [Troubleshooting access rules](rules/troubleshooting.md): Find out why a request was denied or a rule failed.

## Overview

Access rules in MantisBase use a combination of **modes** and **expressions** to control endpoint access. Rules are defined per entity and evaluated automatically by the `hasAccess()` middleware on all entity endpoints.

---

## Rule Types

Every entity supports five access rule types, one for each CRUD operation:

| Rule Type | HTTP Method | Endpoint                              | Purpose                    |
|-----------|-------------|---------------------------------------|----------------------------|
| `list`    | GET         | `/api/v1/entities/<entity>`           | Controls who can list records |
| `get`     | GET         | `/api/v1/entities/<entity>/:id`       | Controls who can view a record |
| `add`     | POST        | `/api/v1/entities/<entity>`           | Controls who can create records |
| `update`  | PATCH       | `/api/v1/entities/<entity>/:id`       | Controls who can update records |
| `delete`  | DELETE      | `/api/v1/entities/<entity>/:id`       | Controls who can delete records |
| `add`     | POST        | `/api/v1/batch/entities/<entity>`     | Same `add` rule, evaluated per item for custom expressions |
| `update`  | PATCH       | `/api/v1/batch/entities/<entity>`     | Same `update` rule, evaluated per item for custom expressions |
| `delete`  | DELETE      | `/api/v1/batch/entities/<entity>`     | Same `delete` rule, evaluated per item for custom expressions |

Each rule has these properties:
- **`mode`** - Determines the access control strategy
- **`expr`** - mbs expression (only evaluated when `mode` is `"custom"`)
- **`entity`** - Optional comma-separated auth entity filter (only when `mode` is `"auth"`)

---

## Evaluation Order

Access checks run in this order on every protected route (HTTP, SSE, WebSocket, file serving):

1. **Admin short-circuit** — if `@auth.type` is `"admin"`, access is granted immediately
2. **`public` mode** — no authentication required
3. **Admin-only mode** (`mode: ""`) — requires admin authentication
4. **`auth` mode** — requires authenticated user; optional `entity` filter restricts which auth entity table the user belongs to
5. **`custom` mode** — evaluates the `expr` mbs expression

The request `@auth` object includes `type` (`guest`, `admin`, or `user`) set during token hydration.

## Access Modes

### Empty Mode (Admin Only)

When `mode` is empty or not set, the endpoint requires admin authentication:

```json
{
  "mode": "",
  "expr": ""
}
```

**Behavior:** Only users authenticated as admins (`mb_admins` entity) can access the endpoint.

### Public Mode

When `mode` is `"public"`, the endpoint is open to everyone:

```json
{
  "mode": "public",
  "expr": ""
}
```

**Behavior:** No authentication required. Anyone can access the endpoint.

### MbAuth Mode

When `mode` is `"auth"`, any valid authenticated user is accepted. Optionally restrict to specific auth entities with the `entity` field:

```json
{
  "mode": "auth",
  "entity": "users"
}
```

```json
{
  "mode": "auth",
  "entity": "users,editors"
}
```

```json
{
  "mode": "auth",
  "entity": "!guests"
}
```

**Behavior:**
- Omit `entity` (or leave it empty) to allow any authenticated user
- Comma-separated values are OR'd: the user's auth entity must match one of the listed names
- A leading `!` negates a token: `!guests` allows any authenticated user except those from the `guests` auth entity
- Admin users (`@auth.type == "admin"`) bypass all rules, including entity filters

**Examples:**

| `entity` value | User from `users` | User from `guests` | Admin |
|----------------|-------------------|--------------------|-------|
| (empty)        | Allowed           | Allowed            | Allowed |
| `users`        | Allowed           | Denied             | Allowed |
| `users,editors`| Allowed           | Denied             | Allowed |
| `!guests`      | Allowed           | Denied             | Allowed |

Prefer `auth` + `entity` over `custom` expressions when you only need to restrict by auth entity table.

### Custom Mode

When `mode` is `"custom"`, the `expr` expression is evaluated:

```json
{
  "mode": "custom",
  "expr": "@auth.id != null && @auth.user.email_verified == true"
}
```

**Behavior:** Access is granted only when the expression returns `true`. Admin users bypass custom rules via the admin short-circuit, so test ownership rules with a non-admin account. Custom rules have no upfront authentication requirement, so guests reach the expression too. When the rule denies the request, guests receive **401** and signed-in users receive **403**.

---

## Default Behavior

### System Tables

System tables (like `mb_tables`, `mb_admins`) always require admin authentication regardless of configured rules.

### Empty Expressions

When `mode` is `"custom"` but `expr` is empty, the expression evaluates to `false`, denying access. But always admins will still have access despite this.

---

## File access

`GET /api/v1/files/<entity>/<file>` uses the same evaluation order as entity routes. Unprotected files with default rules follow the entity `get` rule. Protected file fields require authentication. A file whose rules were overridden is checked against that file's get rule, and custom expressions may use `@record` for the owning record.

Custom `@scripts` files require authentication. The owner and admins can read them; other callers need the file get rule to allow access.

`PATCH /api/v1/files/<entity>/<file>` lets an admin or the file owner replace that file's rules. Invalid custom expressions are rejected with **400**.
