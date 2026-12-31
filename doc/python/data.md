---
title: Data and auth in Python
description: Use the database, entities, and auth from Python.
group: embed
order: 420
label: Python data and auth
---

## Database

`app.db.query(sql, *params)` returns a list of dicts. Each item in `params` is a dict of named parameters (`:name` in the SQL). Values are `None`, `bool`, `int`, `float`, or `str`. The GIL is released while the query runs. `Transaction.query` takes the same arguments and uses the leased session.

```python
rows = app.db.query(
    "SELECT id, title FROM notes WHERE title = :title",
    {"title": "Hello"},
)
```

`connected` and `connection_string` are read-only.

`transaction()` leases one pooled session and starts a transaction. Use it as a context manager. Leaving the block without an exception commits. An exception rolls the transaction back. `query` on the transaction uses that session, so it sees uncommitted writes. `app.db.query` leases a different session and does not.

```python
with app.db.transaction() as tx:
    tx.query("UPDATE notes SET title = :title WHERE id = :id",
             {"title": "Renamed", "id": note_id})
```

`commit()` and `rollback()` end the transaction early.

## Entity

`app.entity(name)` is the table. CRUD checks the schema and talks to the database directly. It does not re-run HTTP access rules. Call these from a route when the route's own middleware has already decided who is allowed in.

| Member | Purpose |
|---|---|
| `id`, `name`, `type`, `is_system`, `has_api` | Schema identity. |
| `schema`, `fields`, `rules` | Schema JSON, field list, and rules object. |
| `field(name)`, `has_field(name)` | One field definition, or whether it exists. |
| `list_rule()`, `get_rule()`, `add_rule()`, `update_rule()`, `delete_rule()` | One rule as `{mode, expr, entity}`. |
| `auth_methods()` | `{password, otp, oauth, requireEmailVerification}` for an auth entity. |
| `auth_method_disabled_reason(method)` | Empty when `password`, `otp`, or `oauth` is enabled. |
| `view_query()` | SQL for a view entity. |
| `create(record, opts=None)` | Insert and return the stored row. |
| `list(opts=None)` | One page of rows ordered by `id`. Same options as `list_page`. Default page size is 50. |
| `list_page(opts=None)` | `{"items", "has_more"}` for that page. |
| `read(id, opts=None)` | One row, or `None`. |
| `update(id, data, opts=None)` | Patch and return the row. |
| `remove(id)` / `delete(id)` | Delete one row. |
| `create_many(records)` / `update_many(records)` / `remove_many(ids)` | Batch write. At most 100 items. File fields are rejected. Returns `{items, ok, failed}`. `update_many` items need a string `id`. `remove_many` accepts id strings or `{id}` objects. |
| `count(filter=None)` | Row count. `filter` is `{field: value}` or operator objects such as `{"price": {"gte": 10}}`. |
| `is_empty()`, `record_exists(id)` | Existence checks. |
| `find_by_columns(value, columns)` | First row matching `value` in any of those columns, or `None`. |

List options:

- `pagination.limit` — page size from 1 to 500, default 50. `list` and `list_page` both apply it.
- `pagination.after` — id of the last row from the previous page
- `filter` — `{field: value}` equality filters, as a dict or a JSON string. Operator objects such as `{"price": {"gte": 10}}` are also accepted.
- `sort` — `created:desc` or another comma-separated field list. `id` is always the tie-break.
- `fields` — comma-separated names or a list of columns to return. `id` is always included.
- `expand` — comma-separated names or a list of foreign-key fields. Related rows load without HTTP access-rule checks. Password, hidden, and secret fields on related rows stay redacted.
- `decrypt_secrets` — when true, return decrypted `secret` values. Accepted by `list`, `list_page`, and `read`.

`list`, `list_page`, `read`, `create`, and `update` omit password fields and any field marked `hidden: true`. `secret` fields are returned as `********`. `read(id, {"keep_passwords": True})` returns password hashes and still omits other hidden fields. `list`, `list_page`, and `read` accept `{"decrypt_secrets": True}` to return decrypted secrets. A field with `writable: false` is rejected on create and update. Batch helpers skip HTTP access rules the same way.

```python
page = app.entity("notes").list_page({
    "pagination": {"limit": 20, "after": last_id},
    "filter": {"title": "Hello"},
})
```

## Auth

`app.auth` issues JWTs and owns API keys and OAuth.

| Method | Purpose |
|---|---|
| `create_token(claims, timeout=-1)` | Sign a JWT. `claims` needs `id` and `entity`. Missing either raises `ValueError`. `timeout` is seconds; `-1` uses the configured lifetime (`adminSessionTimeout`, default 1 hour, for `mb_admins`; `sessionTimeout`, default 24 hours, otherwise). |
| `verify_token(token)` | `{verified, error, claims}`. A rejected token sets `verified` to false and fills `error`. It does not raise. |
| `delete_session(session_id)` | Invalidate a session row. |
| `refresh_session(session_id, entity, user_id)` | Rotate the session and return `{"token": ...}`. A missing session raises `RuntimeError`. |
| `session_timeout(entity, timeout=-1)` | Lifetime in seconds. |
| `request_login_otp(entity, email)` | Email a one-time sign-in code. Unknown addresses still return `{"sent": true}`. |
| `login_with_otp(entity, email, otp)` | Exchange the code for `{"token", "user"}`. |
| `request_email_verification(entity, email, host)` | Send a verification link. `host` is used when `siteDomain` is empty. |
| `confirm_email_verification(entity, token)` | `{"verified": true}`. |
| `request_password_reset(entity, email, host)` | Send a reset link. |
| `confirm_password_reset(entity, token, new_password)` | `{"reset": true}`. |
| `reject_unverified_login(entity, user)` | Raise 403 when the entity requires a verified email and the account is not verified. |
| `notify_email_verification(entity, user_id)` | Send a verification link when SMTP is configured. Missing SMTP is ignored. |

```python
token = app.auth.create_token({"id": user["id"], "entity": "users"}, timeout=3600)
checked = app.auth.verify_token(token)
user_id = checked["claims"]["id"]
```

OTP, verification, and reset calls require SMTP. See [Authentication](../auth.md) for the HTTP equivalents.

### API keys

`app.auth.api_keys` stores hashed keys. `create` and `create_admin` return the raw `key` once.

| Method | Purpose |
|---|---|
| `create(entity, user_id, label, permissions=None, expires_at="")` | Entity-scoped key. |
| `list(entity, user_id)` | Metadata only. |
| `revoke(key_id, entity, user_id)` | Revoke one key owned by that user. Pass `user_id=""` to skip the owner check. |
| `revoke_by_id(key_id)` | Revoke any key. |
| `create_admin(user_id, label, permissions=None, expires_at="")` | Admin key. |
| `list_admin()` | Admin key metadata. |
| `revoke_admin(key_id)` | Revoke an admin key. |

`permissions` is a list of capability strings. An empty list keeps the owner's full access. `expires_at` is a timestamp string, or `""` for no expiry.

### OAuth

`app.auth.oauth` configures providers and completes login. Client secrets stay in the database. The encryption key is not exposed.

| Method | Purpose |
|---|---|
| `add_provider(provider)` / `update_provider(provider_id, updates)` / `remove_provider(provider_id)` / `list_providers()` | Admin provider registry. |
| `enable_provider(entity, provider_id)` / `disable_provider(entity, provider_id)` | Attach a provider to an auth entity. |
| `providers(entity)` | Providers enabled for that entity. |
| `authorize_url(entity, provider, redirect_uri)` | Authorize URL plus stored PKCE state. |
| `handle_callback(entity, provider, code, state)` | Exchange the callback for a session. |
| `link_account(entity, user_id, provider, code, state)` | Link a provider to an existing user. |
| `unlink_account(entity, user_id, provider)` | Remove that link. |
| `linked_accounts(entity, user_id)` | Linked identities. |
