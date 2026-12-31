---
title: Access rules
description: Control who can list, read, add, update, and delete records.
group: concepts
order: 60
label: Access rules
---

MantisBase uses a mode-based access control system with optional custom expressions for fine-grained permissions. Each entity schema defines five access rules that control who can perform CRUD operations.

---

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

## Expression Evaluation

Custom rules use **mbs**, a small expression language. An expression is a single value computation with no assignments, loops or side effects. Context variables start with `@`.

### Authentication Context (`@auth`)

Contains information about the caller:

```
@auth.type         // "guest", "user", or "admin"
@auth.mode         // "none", "api", or "jwt"
@auth.auth_method  // "api_key", "jwt", or null for guests
@auth.id           // User's unique identifier (null for guests)
@auth.entity       // Entity table the user authenticated against (e.g., "users", "mb_admins")
@auth.token        // JWT token string (null for guests)
@auth.user         // Full user record from database (null if not found or guest)
```

**Example:**
```
// Check if the user is authenticated
@auth.id != null

// Access user fields
@auth.user.email_verified == true
@auth.user.role == "editor"
```

### Request Context (`@req`)

Contains data from the current HTTP request:

```
@req.remoteAddr    // Client IP address
@req.remotePort    // Client port
@req.localAddr     // Server IP address
@req.localPort     // Server port
@req.body          // Request body as a JSON object
```

`@req.body` holds the JSON body of `POST`, `PATCH` and `PUT` requests, or the form fields of a multipart request. On batch routes it holds the item being checked. For other requests it is an empty object. A `PATCH` body only contains the fields being changed; use `@record` for the stored values.

**Example:**
```
// Access request body fields on create
@req.body.author_id == @auth.id
@req.body.status in ["draft", "review"]
```

### Record Context (`@record`)

`@record` is the stored row. The `list`, `get`, `update` and `delete` rules may reference it; `add` rules may not, because no row exists yet.

```
@auth.id == @record.owner_id
```

- **`get`, `update`, `delete`**: the row is loaded before the rule runs. `update` rules see the values from before the change. If the row does not exist, signed-in users receive **404** and guests receive **401**.
- **`list`**: the rule filters the result. Callers only receive the rows it allows. See [List Rules](#list-rules).
- **Batch**: each item is checked against its own stored row. One denied item rejects the whole request.
- **Files**: `@record` is the record that owns the file. For `@scripts` files it is the file's catalog entry.

Hidden and password fields are not available on `@record`.

### List Rules

A `list` rule that reads `@record` is translated to a SQL condition and combined with the caller's `filter`, sorting and pagination. Only part of the expression language can be translated:

- `==`, `!=`, `in` and `not in` between one `@record` field and a value that does not read `@record`
- `&&`, `||` and `!`
- Boolean fields on their own, such as `@record.published`
- Any expression that does not read `@record`, such as `@auth.user.role == 'editor'`

```
@record.published || @record.owner_id == @auth.id
@record.team_id in @auth.user.teams
```

Ordering comparisons, methods on `@record` fields, comparisons between two `@record` fields, `let` bindings, and hidden, password, secret, JSON, list and multi-file fields are not supported. Date fields can only be compared with `null`. Saving a list rule that cannot be translated returns **400**.

A missing value never matches rows without an owner: for a guest, `@record.owner_id == @auth.id` matches nothing. When a rule cannot match any row for the caller, the request is denied instead of returning an empty list.

---

## Rule Examples

### Public Access

Make an endpoint accessible to everyone:

```json
{
  "rules": {
    "list": {"mode": "public", "expr": ""},
    "get": {"mode": "public", "expr": ""}
  }
}
```

### Admin Only

Restrict access to admins only:

```json
{
  "rules": {
    "delete": {"mode": "", "expr": ""}
  }
}
```

### Authenticated Users Only

Allow any authenticated user:

```json
{
  "rules": {
    "add": {"mode": "auth", "expr": ""},
    "update": {"mode": "auth", "expr": ""}
  }
}
```

### Ownership-Based Rules

Only let users create records owned by themselves:

```json
{
  "rules": {
    "add": {"mode": "custom", "expr": "@auth.id == @req.body.author_id"}
  }
}
```

Only let owners see, change and delete their records:

```json
{
  "rules": {
    "list": {"mode": "custom", "expr": "@auth.id == @record.author_id"},
    "get": {"mode": "custom", "expr": "@auth.id == @record.author_id"},
    "update": {
      "mode": "custom",
      "expr": "@auth.id == @record.author_id && (!@req.body.has('author_id') || @req.body.author_id == @auth.id)"
    },
    "delete": {"mode": "custom", "expr": "@auth.id == @record.author_id"}
  }
}
```

The second half of the `update` rule stops an owner from assigning the record to someone else.

### Role-Based Rules

Check user properties from the database:

```json
{
  "rules": {
    "list": {
      "mode": "custom",
      "expr": "@auth.user.email_verified == true && @auth.user.role == 'premium'"
    }
  }
}
```

### Complex Conditional Rules

Combine multiple conditions:

```json
{
  "rules": {
    "add": {
      "mode": "custom",
      "expr": "@auth.user.role == 'editor' || (@auth.id == @req.body.author_id && @req.body.status == 'draft')"
    },
    "delete": {
      "mode": "custom",
      "expr": "@auth.user.role in ['editor', 'moderator']"
    }
  }
}
```

### Network and Time Rules

```
@req.remoteAddr.inCidr("10.0.0.0/8")
@auth.user != null && @auth.user.created.parseDate() < now() - days(7)
```

---

## Setting Rules via API

### During Schema Creation

```json
{
  "name": "posts",
  "type": "base",
  "fields": [
    {"name": "title", "type": "string", "required": true},
    {"name": "content", "type": "string"},
    {"name": "author_id", "type": "string", "required": true}
  ],
  "rules": {
    "list": {"mode": "public", "expr": ""},
    "get": {"mode": "public", "expr": ""},
    "add": {"mode": "custom", "expr": "@auth.id == @req.body.author_id"},
    "update": {"mode": "custom", "expr": "@auth.user.role == 'editor'"},
    "delete": {"mode": "", "expr": ""}
  }
}
```

### Updating Existing Rules

```json
PATCH /api/v1/schemas/posts

{
  "rules": {
    "list": {"mode": "auth", "expr": ""},
    "get": {"mode": "auth", "expr": ""},
    "update": {"mode": "custom", "expr": "@auth.user.email_verified == true"}
  }
}
```

---

### Checking an Expression

Admins can check an expression without saving it:

```bash
curl -X POST http://localhost:7070/api/v1/rules/check \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{"expr": "auth.id != null"}'
```

The response contains `valid`, a list of `diagnostics` with optional fixes, the `catalog` of available methods and functions, and the context `schema`. Set `"record": true` to allow `@record`, and pass `fields` and `userFields` to supply known entity and user fields.

---

## Expression Language

### Validation

Saving a new or changed custom rule checks its expression. Syntax errors, unknown methods or functions, wrong argument counts, unknown context variables and unknown fields on `@auth` or `@req` are rejected with **400**. `@auth.user`, `@req.body` and `@record` accept any field name. Rules that are already stored keep loading, and an update only checks the rules it changes.

### Evaluation Semantics

- The result must be `true` or `false`. Any other result denies access.
- Type errors and invalid operations abort evaluation and deny access.
- Missing fields and fields read from `null` are `null`.
- `==` between two missing values is `false`. Comparing with the literal `null` still works.
- `!=` is `true` when only one side is missing, and `!` is `true` for a missing value.

### Supported Operations

- **Comparison**: `==`, `!=`, `<`, `<=`, `>`, `>=`, `in`, `not in`
- **Logical**: `&&`, `||`, `!`
- **Arithmetic**: `+`, `-`, `*`, `/`, `%`, `^`
- **Conditional**: `cond ? a : b`, `value ?? fallback`
- **Property access**: `@auth.user.email`, `@req.body["title"]`
- **Literals**: numbers, `'single'` and `"double"` quoted strings, `` `templates ${@auth.id}` ``, arrays and objects
- **Local bindings**: `let owner = @req.body.owner_id; owner == @auth.id`
- **Lambdas**: `@req.body.tags.all(tag => tag.size() < 20)`, only as arguments to collection methods
- **Comments**: `// line` and `/* block */`

### Built-in Methods

| Kind | Methods |
|------|---------|
| General | `type()`, `size()`, `len()`, `isEmpty()`, `has(x)`, `toString()`, `toNumber()`, `parseInt()` |
| Strings | `contains()`, `startsWith()`, `endsWith()`, `indexOf()`, `toLowerCase()`, `toUpperCase()`, `trim()`, `trimStart()`, `trimEnd()`, `replace()`, `replaceAll()`, `substring()`, `substr()`, `slice()`, `split()`, `padStart()`, `padEnd()`, `concat()`, `matches()`, `inCidr()` |
| Arrays | `any()`, `all()`, `filter()`, `map()`, `find()`, `count()`, `sum()`, `min()`, `max()`, `join()`, `concat()`, `slice()`, `indexOf()`, `first()`, `last()` |
| Objects | `keys()`, `values()` |
| Numbers | `abs()`, `floor()`, `ceil()`, `round()` |
| Dates | `parseDate()`, `formatDate()` |

`matches()` takes a glob pattern with `*` and `?`. Dates are epoch milliseconds.

Free functions include `now()`, `min()`, `max()`, `seconds(n)`, `minutes(n)`, `hours(n)`, `days(n)` and `weeks(n)`.

### Limits

Expressions may be up to 64 KiB and nest up to 256 levels. Each evaluation has memory and work budgets, and exceeding one denies access. String repetition with `*` is disabled. Compiled programs are cached by expression source; `@auth`, `@req`, and `@record` are still bound per evaluation.

### Common Patterns

```
// Check authentication
@auth.id != null

// Check a user property
@auth.user.email_verified == true

// Check the request body on create
@req.body.user_id == @auth.id

// Provide a fallback for missing values
(@req.body.priority ?? 0) <= 5

// Complex conditions
@auth.user.role == "editor" || (@auth.id == @req.body.owner_id && @auth.user.active == true)
```

---

## Default Behavior

### System Tables

System tables (like `mb_tables`, `mb_admins`) always require admin authentication regardless of configured rules.

### Empty Expressions

When `mode` is `"custom"` but `expr` is empty, the expression evaluates to `false`, denying access. But always admins will still have access despite this.

---

## Best Practices

### 1. Start Restrictive

Begin with strict rules and gradually relax them:

```json
// Start with admin-only
{"mode": "", "expr": ""}

// Then allow authenticated users
{"mode": "auth", "expr": ""}

// Finally, add custom conditions
{"mode": "custom", "expr": "@auth.user.email_verified == true"}
```

### 2. Use Consistent Field Names

Establish consistent naming for ownership fields across your entities:

```
@auth.id == @req.body.owner_id
```

### 3. Handle Missing Values

Guard methods and ordering comparisons that may receive a missing value:

```
@auth.user != null && @auth.user.email.endsWith("@example.com")
(@req.body.priority ?? 10) <= 5
```

Prefer positive checks over `!=` when a missing value should deny access.

### 4. Test Edge Cases

Test your rules with:
- Unauthenticated users (guests)
- Authenticated users from different entities
- Admin users
- Users with missing or null properties

---

## Troubleshooting

### Access Denied Errors

1. **Check authentication**: Verify the user is properly authenticated
2. **Check mode**: Ensure the mode matches your intended behavior
3. **Check expression**: For custom mode, verify the expression syntax
4. **Check user data**: Ensure `@auth.user` exists and has expected properties
5. **Check logs**: Look for `Rule expression failed` warnings in server logs

### Expression Errors

If saving a rule fails with **400**:
- Prefix context variables with `@`
- Use `==` and `!=` instead of `===` and `!==`
- Check method names and argument counts

If an expression fails to evaluate:
- Make sure the result is a boolean
- Guard values that may be missing
- Remember that `@req.body` is empty for `GET` and single-record `DELETE` requests, and that a `PATCH` body only holds the changed fields

### Common Mistakes

```
// Wrong: missing @ prefix
auth.id != null

// Right
@auth.id != null

// Wrong: the result is a string
@auth.user.email

// Right: the result is a boolean
@auth.user.email != null

// Wrong: also allows guests
@auth.entity != "guests"

// Right
@auth.entity == "users"
```

---

## File access

`GET /api/v1/files/<entity>/<file>` uses the same evaluation order as entity routes. Unprotected files with default rules follow the entity `get` rule. Protected file fields require authentication. A file whose rules were overridden is checked against that file's get rule, and custom expressions may use `@record` for the owning record.

Custom `@scripts` files require authentication. The owner and admins can read them; other callers need the file get rule to allow access.

`PATCH /api/v1/files/<entity>/<file>` lets an admin or the file owner replace that file's rules. Invalid custom expressions are rejected with **400**.

## Summary

MantisBase access rules provide flexible, mode-based access control with optional custom expressions. Use modes for simple cases (`public`, `auth`, empty for admin) and custom expressions for complex, fine-grained permissions.
