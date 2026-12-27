---
name: mantisbase-access-rules
description: >-
  MantisBase access rules: public, auth, custom expressions, admin-only, entity
  filters. Use when securing CRUD operations or debugging 401/403 responses.
---

# MantisBase Access Rules

Each entity has five rules: `list`, `get`, `add`, `update`, `delete`.

## Modes

| mode | Behavior |
|------|----------|
| `"public"` | No auth required |
| `"auth"` | Any authenticated user; optional `entity` filter |
| `"custom"` | Evaluate `expr` mbs expression |
| `""` (empty) | Admin only |

## Evaluation order

1. Admin short-circuit (`@auth.type == "admin"`) → allow
2. `public` → allow
3. Empty mode → admin only
4. `auth` → check token + optional entity filter
5. `custom` → evaluate expression

## MbAuth entity filter

```json
{"mode": "auth", "entity": "editors"}
{"mode": "auth", "entity": "users,editors"}
{"mode": "auth", "entity": "!guests"}
```

## Custom expressions

Common patterns:

```
@auth.id == @req.body.author_id
@auth.id != null
@auth.user.role == "editor" || @auth.id == @req.body.owner_id
```

Context variables use an `@` prefix: `@auth.type`, `@auth.mode`, `@auth.auth_method`, `@auth.id`, `@auth.entity`, `@auth.token`, `@auth.user.*`, `@req.remoteAddr`, `@req.remotePort`, `@req.localAddr`, `@req.localPort` and `@req.body.*`. `@req.body` is filled for `POST` requests and batch items. File custom rules also receive the owning record as `@record` (`@record.owner_id`).

The result must be a boolean. `==` between two missing values is `false`. Invalid expressions are rejected with 400 when saved; `POST /api/v1/rules/check` reports diagnostics.

Batch routes (`POST`/`PATCH`/`DELETE /api/v1/batch/entities/<entity>`) use the same `add`, `update`, and `delete` rules. Custom expressions run once per item, with that item as `@req.body`.

## Examples

- Owner-only create: [`examples/04-access-rules/schemas/posts-owner-only.json`](../../examples/04-access-rules/schemas/posts-owner-only.json)
- MbEntity filter: [`examples/04-access-rules/schemas/multi-role-users.json`](../../examples/04-access-rules/schemas/multi-role-users.json)

## Debugging status codes

| Code | Typical cause |
|------|---------------|
| 400 | Invalid custom expression when saving rules |
| 401 | Missing/invalid/expired token |
| 403 | Authenticated but rule denied (custom expr false) |
| 404 | Wrong auth entity name on login route |

Prefer `auth` + `entity` over `custom` when only filtering by auth table.

## Docs

- [Access Rules](../../doc/rules.md)
