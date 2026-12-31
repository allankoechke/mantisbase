---
title: Rule examples
description: Ready-made access rules and how to apply them.
group: concepts
order: 80
label: Rule examples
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
