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
@auth.id == @record.author_id
@auth.id != null
@auth.user.role == "editor" || @auth.id == @req.body.owner_id
```

Context variables use an `@` prefix: `@auth.type`, `@auth.mode`, `@auth.auth_method`, `@auth.id`, `@auth.entity`, `@auth.token`, `@auth.user.*`, `@req.remoteAddr`, `@req.remotePort`, `@req.localAddr`, `@req.localPort` and `@req.body.*`. `@req.body` is filled for `POST`, `PATCH` and `PUT` requests and batch items; a `PATCH` body only has the changed fields.

`@record` is the stored row in `list`, `get`, `update` and `delete` rules, and the owning record in file rules. `add` rules cannot use it. Use `@record` for ownership checks on existing rows, not `@req.body`, which the caller controls.

`list` rules that read `@record` filter rows in SQL. They support `==`, `!=`, `in`, `not in`, `&&`, `||`, `!` and boolean fields; anything else is rejected with 400 when saved.

The result must be a boolean. `==` between two missing values is `false`. Invalid expressions are rejected with 400 when saved; `POST /api/v1/rules/check` reports diagnostics.

Batch routes (`POST`/`PATCH`/`DELETE /api/v1/batch/entities/<entity>`) use the same `add`, `update`, and `delete` rules. Custom expressions run once per item, with that item as `@req.body` and its stored row as `@record`.

## Examples

- Owner-only create: [`examples/04-access-rules/schemas/posts-owner-only.json`](../../examples/04-access-rules/schemas/posts-owner-only.json)
- MbEntity filter: [`examples/04-access-rules/schemas/multi-role-users.json`](../../examples/04-access-rules/schemas/multi-role-users.json)

## Debugging status codes

| Code | Typical cause |
|------|---------------|
| 400 | Invalid custom expression when saving rules |
| 401 | Missing/invalid/expired token, or a guest denied by a custom rule |
| 403 | Authenticated but rule denied (custom expr false) |
| 404 | Wrong auth entity name on login route |

Admins bypass every rule, so test with a non-admin token.

Prefer `auth` + `entity` over `custom` when only filtering by auth table.

## Docs

- [Access Rules](../../doc/rules.md)
- [Rule expressions](../../doc/rules/expressions.md)
- [Rule examples](../../doc/rules/examples.md)
- [Troubleshooting](../../doc/rules/troubleshooting.md)
