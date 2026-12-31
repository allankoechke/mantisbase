---
title: Schemas
description: Define entities, fields, views, indexes, and foreign keys.
group: concepts
order: 40
label: Schemas
---

Admin-only schema CRUD, field types, hidden/password/secret fields, views, indexes, and foreign keys.

## Schema Management API

Schema management endpoints allow you to create, read, update, and delete entity schemas. **These endpoints require admin authentication only.**

| Method | Endpoint                              | Description              |
|--------|---------------------------------------|--------------------------|
| GET    | `/api/v1/schemas`                     | List all schemas         |
| GET    | `/api/v1/schemas/:schema_name_or_id`  | Get a specific schema     |
| POST   | `/api/v1/schemas`                     | Create a new schema      |
| PATCH  | `/api/v1/schemas/:schema_name_or_id` | Update a schema           |
| DELETE | `/api/v1/schemas/:schema_name_or_id` | Delete a schema           |

### Example: Create a Schema

**Base MbEntity (Standard Table):**

```bash
curl -X POST http://localhost:7070/api/v1/schemas \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{
    "name": "posts",
    "type": "base",
    "fields": [
      {"name": "title", "type": "string", "required": true},
      {"name": "content", "type": "string"},
      {"name": "author_id", "type": "string", "required": true}
    ],
    "rules": {
      "list": {"mode": "public", "expr": ""},
      "get": {"mode": "auth", "entity": "users"},
      "add": {"mode": "custom", "expr": "@auth.id == @req.body.author_id"},
      "update": {"mode": "auth", "entity": "users,students"},
      "delete": {"mode": "custom", "expr": "@auth.entity == \"editors\""}
    }
  }'
```

**View MbEntity (SQL View):**

```bash
curl -X POST http://localhost:7070/api/v1/schemas \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{
    "name": "published_posts",
    "type": "view",
    "view_query": "SELECT * FROM posts WHERE status = '\''published'\''",
    "rules": {
      "list": {"mode": "public", "expr": ""},
      "get": {"mode": "public", "expr": ""}
    }
  }'
```

**MbAuth MbEntity (Authentication Table):**

```bash
curl -X POST http://localhost:7070/api/v1/schemas \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{
    "name": "users",
    "type": "auth",
    "fields": [
      {"name": "email", "type": "string", "required": true, "unique": true},
      {"name": "full_name", "type": "string"}
    ],
    "rules": {
      "list": {"mode": "auth", "expr": ""},
      "get": {"mode": "auth", "expr": ""},
      "add": {"mode": "public", "expr": ""},
      "update": {"mode": "custom", "expr": "@auth.entity == 'users' && @auth.user.email_verified == true"},
      "delete": {"mode": "", "expr": ""}
    },
    "auth": {"password": true, "otp": false, "oauth": false, "requireEmailVerification": false}
  }'
```

`auth` is only valid on auth entities. Password login defaults to enabled. OTP and OAuth default to disabled. `requireEmailVerification` defaults to off. Change the flags with an admin `PATCH /api/v1/schemas/<name>`; other clients receive **403** on a disabled login route. Auth tables also store `email_verified` (default `false`). Admin accounts do not. See [Authentication API](auth.md#login-methods).

### MbEntity Types

MantisBase supports three entity types:

| Type | Description | Fields | Special Properties |
|------|-------------|--------|-------------------|
| `base` | Standard database table | Yes | Standard CRUD operations |
| `auth` | Authentication entity | Yes | Includes password, email, and user management fields automatically |
| `view` | SQL view (read-only) | No | Requires `view_query` instead of fields |

### MbEntity Name Validation

MbEntity names must follow these rules:
- **Alphanumeric and underscores only** - Only letters, numbers, and `_` characters allowed
- **Maximum 64 characters** - Names cannot exceed 64 characters
- **Not empty** - Names must contain at least one character

Invalid names will be rejected with a 400 error.

### Field Name Validation

Field names follow the same rules as entity names:

- **Alphanumeric and underscores only** — letters, numbers, and `_`
- **Maximum 64 characters**
- **Not empty**

Invalid field names are rejected with a **400** error when creating or updating schemas.

### Hidden and read-only fields

| Property | Type | Default | Meaning |
|----------|------|---------|---------|
| `hidden` | bool | `false` | Store the value, but leave it out of list, get, create, and update responses, and out of realtime payloads. |
| `writable` | bool | `true` | When `false`, create and update reject the field with **400**. |

A hidden field stays writable for a caller who passes the `add` or `update` rule. Set `"writable": false` when the value must not be sent by clients.

A field named `password`, or any field typed `password`, is always hidden. Setting `"hidden": false` on it has no effect.

```json
{"name": "api_token", "type": "string", "hidden": true}
{"name": "legacy_code", "type": "string", "writable": false}
{"name": "pin", "type": "password"}
{"name": "smtp_key", "type": "secret"}
```

### Password and secret fields

| Type | Storage | Default API read | Notes |
|------|---------|------------------|-------|
| `password` | bcrypt hash | omitted | `@password` is applied from the type. Updates that send `********` leave the hash unchanged. Login and password reset use the password-typed field. |
| `secret` | AES-256-GCM (`MB_FIELD_ENCRYPTION_KEY`) | `********` | Plaintext is capped at 4096 characters. Missing key fails writes except the `--dev` fallback. Do not reuse `MB_JWT_SECRET`. |

Existing auth schemas that stored `password` as `string` are rewritten to type `password` on startup. Stored bcrypt hashes are not re-hashed. To turn a plaintext `string` into `secret`, change the type and write the value again, or run a controlled migration that encrypts existing rows. Until that write, server-side decrypt treats unprefixed values as legacy plaintext.

### View Query Validation

`view` entities require a `view_query` that:

- Is a single `SELECT` or `WITH ... SELECT` (case-insensitive after trimming)
- Contains **no semicolons** (multiple statements are rejected)
- Contains **no SQL comments** (`--` or `/* */`) that could hide a second statement
- Contains **no DDL/DML keywords** (e.g. `INSERT`, `UPDATE`, `DELETE`, `DROP`, `ATTACH`)
- Returns an **`id` column** in the result set (select `id`, `… AS id`, or `SELECT *` from a table that has `id`)

Invalid view queries are rejected with a **400** error. If the query passes these checks but the database rejects `CREATE VIEW`, or the created view has no `id` column, the response is also **400**.

View entities are read-only: row create/update/delete returns **400** (`Views are read-only`). Deleting the schema drops the underlying SQL view.

List, filter, sort, and field projection work on the columns the view returns. See [Query and batch](query.md).

### Updating Schemas

When updating a schema, you can add, update, or remove fields:

```bash
curl -X PATCH http://localhost:7070/api/v1/schemas/posts \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{
    "fields": [
      {"name": "new_field", "type": "string"},           // Add new field
      {"id": "field_id_123", "type": "text"},            // Update existing field by ID
      {"id": "old_field_id", "op": "delete"}              // Remove field
    ]
  }'
```

**Field Operations:**
- **Add**: Include a field with a `name` that doesn't exist
- **Update**: Include a field with an existing `id`
- **Delete**: Include a field with an existing `id` and `"op": "delete"` or `"op": "remove"`

Index `name` and `columns` must be 1–64 letters, digits, or underscores. Any other character returns **400** and the index is not created.

On SQLite, changes to `required`, `unique`, `primary_key`, foreign keys, or column defaults rebuild the table inside one transaction and recreate realtime triggers. The request returns **400** when that rebuild would drop data: a `required` column that already contains nulls, a `unique` or primary-key column whose values are not unique, or a type change that cannot hold the existing values. The error names the column.

> ⚠️ **Admin Only**: All schema endpoints require admin authentication. Regular users cannot access these endpoints.

---

### Field types

Supported types: `string`, `int`, `double`, `bool`, `date`, `json`, `file`, `password`, and `secret`.

A `date` field stores a UTC timestamp with one-second precision and returns it as `YYYY-MM-DD HH:MM:SS`. Writes accept that form, `YYYY-MM-DD`, `YYYY-MM-DDTHH:MM`, and `YYYY-MM-DDTHH:MM:SS`, with `T` or a space between the date and time. A trailing `Z` or numeric offset such as `+03:00` converts the value to UTC, and a value without one is read as UTC. Date-only values use `00:00:00`, and fractional seconds are dropped. An empty string or `null` clears an optional field. Invalid dates return **400**. [Date filters](query.md) read values the same way.

A `default_value` in a date field's `constraints` accepts the same formats and is saved in the UTC form. For example, `"default_value": "2026-01-02T03:04:05+03:00"` becomes `"2026-01-02 00:04:05"`. An invalid default returns **400**.

A `file` field stores one filename. Set `"multiple": true` to store a JSON array. See [File Handling](files.md).

Use `"unique": true` on a field. `is_unique` is not a schema key.

### Indexes

Pass an `indexes` array of `{name, columns, unique}` objects. Index `name` and `columns` must be 1–64 letters, digits, or underscores.

```json
{"name": "posts", "type": "base", "indexes": [{"name": "posts_title", "columns": ["title"]}]}
```

`PATCH /api/v1/schemas/:name` replaces the whole `indexes` array and applies the difference to the database in the same transaction. Removed and changed indexes are dropped before field changes, and new or changed indexes are created after field and table renames. Send `{"indexes": []}` to remove every index.

- Index names must be unique, and every column must be a field of the entity.
- Renaming a field also renames it in the entity's indexes unless the same request sends `indexes`.
- Deleting an indexed field fails unless the same request sends an `indexes` array without that column.
- A unique index over rows with duplicate values returns 400 and leaves the schema unchanged.
- View entities cannot have indexes.

### Foreign Key Relationships

Foreign keys allow you to establish relationships between entities. When creating or updating schemas with foreign key fields, MantisBase automatically validates the relationships.

#### Foreign Key Structure

Foreign keys are defined using a `foreign_key` object in the field definition:

```json
{
  "name": "post_id",
  "type": "string",
  "foreign_key": {
    "entity": "posts",
    "field": "id",
    "on_update": "CASCADE",
    "on_delete": "CASCADE"
  }
}
```

#### Foreign Key Properties

| Property | Type | Required | Default | Description |
|----------|------|----------|---------|-------------|
| `entity` | string | Yes | - | Name of the referenced entity (table) |
| `field` | string | No | `"id"` | Column name in the referenced entity |
| `on_update` | string | No | `"RESTRICT"` | Action when referenced record is updated |
| `on_delete` | string | No | `"RESTRICT"` | Action when referenced record is deleted |

#### Foreign Key Policies

Both `on_update` and `on_delete` support the following policies:

| Policy | Description |
|--------|-------------|
| `CASCADE` | Automatically update/delete related records |
| `SET NULL` | Set foreign key field to NULL when referenced record is updated/deleted |
| `RESTRICT` | Prevent update/delete if related records exist (default) |
| `NO ACTION` | Similar to RESTRICT, but checked after the operation |
| `SET DEFAULT` | Set foreign key field to its default value |

#### Foreign Key Validation

When creating or updating schemas with foreign keys, MantisBase automatically validates:

1. **Referenced MbEntity Exists** - The entity referenced by `foreign_key.entity` must exist (create the target first, or use a self-reference)
2. **Referenced Field Exists** - The field specified in `foreign_key.field` must exist in the referenced entity
3. **Type Match** - The FK field type must match the referenced field type (e.g. string→string, int→int)

Validation failures return **400** before DDL runs.

Reads can include the related row with `expand=<fk field>` on get and list. See [Query Parameters](query.md).

#### Examples

**Example 1: Comments with Post Reference**

```json
{
  "name": "comments",
  "type": "base",
  "fields": [
    {"name": "content", "type": "string", "required": true},
    {
      "name": "post_id",
      "type": "string",
      "required": true,
      "foreign_key": {
        "entity": "posts",
        "field": "id",
        "on_delete": "CASCADE"
      }
    }
  ]
}
```

**Example 2: User Profile with User Reference**

```json
{
  "name": "profiles",
  "type": "base",
  "fields": [
    {"name": "bio", "type": "string"},
    {
      "name": "user_id",
      "type": "string",
      "required": true,
      "foreign_key": {
        "entity": "users",
        "field": "id",
        "on_update": "CASCADE",
        "on_delete": "CASCADE"
      }
    }
  ]
}
```

**Example 3: Removing a Foreign Key**

To remove a foreign key constraint, set `foreign_key` to `null`:

```bash
PATCH /api/v1/schemas/comments
{
  "fields": [
    {
      "id": "post_id_field_id",
      "foreign_key": null
    }
  ]
}
```

#### Constraint Naming

Foreign key constraints are automatically named using the pattern: `fk_<table_name>_<field_name>`

For example, a foreign key on `post_id` in the `comments` table would create a constraint named `fk_comments_post_id`.

Set `"has_api": false` to keep a table off the entity REST routes.
