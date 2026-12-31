---
name: mantisbase-schemas
description: >-
  Define MantisBase entity schemas, field types, validators, and foreign keys.
  Use when creating tables, migrations, or CRUD APIs via JSON schema.
---

# MantisBase Schemas

## Schema skeleton

```json
{
  "name": "my_entity",
  "type": "base",
  "fields": [
    {"name": "title", "type": "string", "required": true}
  ],
  "rules": {
    "list": {"mode": "public", "expr": ""},
    "get": {"mode": "public", "expr": ""},
    "add": {"mode": "auth", "expr": ""},
    "update": {"mode": "auth", "expr": ""},
    "delete": {"mode": "", "expr": ""}
  }
}
```

## MbEntity types

| type | Purpose |
|------|---------|
| `base` | Standard CRUD entity |
| `auth` | User accounts with login (`email`, `password`, `email_verified`). `auth.password` defaults on; `auth.otp`, `auth.oauth`, and `auth.requireEmailVerification` default off. Admins toggle them with `PATCH /api/v1/schemas/{name}`. Existing auth tables gain `email_verified` on startup. Admin accounts do not. |
| `view` | Read-only SQL view (advanced) |

## Common field types

`string`, `int`, `double`, `bool`, `date`, `json`, `file`, `password`, `secret`

A `date` field is stored as UTC `YYYY-MM-DD HH:MM:SS`. It accepts ISO 8601 values with `Z` or an offset, and invalid dates return 400.

A `file` field stores one filename. Set `"multiple": true` to store a JSON array of filenames. Optional file keys: `maxSelect`, `mimeTypes`, `maxSize`, `protected`.

```json
{"name": "attachment", "type": "file"}
{"name": "gallery", "type": "file", "multiple": true, "maxSelect": 5}
```

`password` hashes with bcrypt on write and is always omitted from API and realtime payloads. `secret` encrypts with AES-256-GCM using `MB_FIELD_ENCRYPTION_KEY` (32+ chars). Default reads return `********`. Admin GET/list may pass `decrypt_secrets=1`. `--dev` uses a documented insecure key when the env var is unset. Do not reuse `MB_JWT_SECRET`.

## Hidden fields

`"hidden": true` stores the value and omits it from list, get, create, update, and realtime payloads. Password fields are always hidden. Hidden fields stay writable unless `"writable": false`, which rejects create and update with **400**. Send `********` on update to leave a stored password or secret unchanged.

```json
{"name": "api_token", "type": "string", "hidden": true}
{"name": "pin", "type": "password"}
{"name": "smtp_key", "type": "secret"}
```

## MbValidators (constraints)

```json
{"name": "email", "type": "string", "constraints": {"validator": "@email"}}
{"name": "password", "type": "password"}
```

## Foreign keys

Referenced entity must exist before the dependent schema (self-references are allowed):

```json
{
  "name": "user_id",
  "type": "string",
  "foreign_key": {
    "entity": "users",
    "field": "id",
    "on_delete": "CASCADE"
  }
}
```

See [`examples/03-ecommerce/schemas/`](../../examples/03-ecommerce/schemas/).

`GET` and list accept `expand=author` for foreign-key fields on that entity (depth 1). Related rows follow the target `get`/`list` rules; a denied expand keeps the id. Unknown names return **400**.

List accepts `sort=created:desc`, operator filters such as `filter={"price":{"gte":10}}`, and `fields=id,title`. Equality filters such as `filter={"title":"Hello"}` still work.

## Apply schema

**API:** `POST /api/v1/schemas` with admin Bearer token.

**CLI migration:** numbered `*.js` in migrations dir. Pending files apply on app start, or run `mantisbase migrate apply --up`.

Each file calls `migrate(function (app) { app.schemas.create({...}); }, function (app) { app.schemas.drop("name"); })`. Use `app.schemas.update` for field changes and `app.db().query` for data SQL. Applied filenames are recorded in `mb_migrations`. Roll back the last applied file with `mantisbase migrate apply --down` (optional `--id`). `--down` needs a `down` function. `mantisbase migrate diff` writes the next JS file from the live schema. `--automigrate` (default on with `--dev`) writes that file after each schema change; the `automigrate` setting can override it. JSON schemas are still used by `POST /api/v1/schemas` and `migrate schema`.

On SQLite, `required`, `unique`, `primary_key`, foreign key, and default changes rebuild the table. A rebuild that would drop data returns **400** and names the column.

Index names and columns must be 1–64 letters, digits, or underscores. Anything else returns **400** and creates no index.

## Examples

- Blog: [`examples/01-blog/schemas/posts.json`](../../examples/01-blog/schemas/posts.json)
- MbAuth users: [`examples/02-auth-users/schemas/users.json`](../../examples/02-auth-users/schemas/users.json)
- Migrations: [`examples/migrations/`](../../examples/migrations/)

## Docs

- [Schemas](../../doc/schemas.md)
- [Query and batch](../../doc/query.md)
- [CLI migrate](../../doc/cmd.md#migrate)
