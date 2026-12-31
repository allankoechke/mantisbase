---
title: Services in Python
description: Use files, settings, logs, realtime, and mail from Python.
group: embed
order: 430
label: Python services
---

## Files

`app.files` reads and writes entity upload directories under the data directory. Paths are checked for traversal.

| Method | Purpose |
|---|---|
| `base_dir` | Root directory for entity files. |
| `create_dir(entity)` / `rename_dir(old, new)` / `delete_dir(entity)` | Entity directories. |
| `dir_path(entity, create_if_missing=False)` | Absolute directory. |
| `file_path(entity, filename)` | Absolute file path. |
| `get_file_path(entity, filename)` | That path when the file exists, otherwise `None`. |
| `file_exists(entity, filename)` / `remove_file(entity, filename)` / `remove_files(entity, filenames)` | Existence and deletion. |
| `canonical_path(path)` | Canonical path inside the files root, or `MantisError` 400. |
| `is_canonical(path)` | Whether `canonical_path` would succeed. |
| `save_custom(filename, content, owner_id, owner_entity="")` | Store a `@scripts` file for `owner_id`. |
| `list_custom(owner_id="")` | Custom catalog rows. Empty `owner_id` lists every owner. |
| `get_custom(filename)` | Stored path, or `None` when missing. |
| `remove_custom(filename)` | Delete the custom file and catalog row. |

## Settings

`app.settings` is the same record as the admin Settings page and `PATCH /api/v1/sys/settings/config`.

| Method | Purpose |
|---|---|
| `get(key)` | One top-level value. Missing keys are `None`. A stored SMTP password is returned as `"********"`. |
| `set(key, value)` | Persist a JSON value and apply it. Pass `"********"` or omit `smtp.password` to keep the stored password. Pass `""` to clear it. |
| `configs()` | Full settings dict with the SMTP password redacted. |
| `reload()` | Re-read the database and apply SMTP and CORS again. |

```python
app.settings.set("smtp", {
    "host": "smtp.example.com",
    "port": 587,
    "user": "mailer",
    "password": "s3cret",
    "from": "app@example.com",
    "tls": True,
})
```

`MB_DISABLE_CONFIG_MUTATIONS` blocks the dashboard and the PATCH route. `settings.set` still writes, because it runs inside the process.

## Logs

`app.logs.trace`, `debug`, `info`, `warn`, `critical`, and `error` take `(origin, message, details="", data=None)`. `error` is `critical`. `info`, `warn`, and `critical` are queued into `mb_logs`. `debug` and `trace` stay on the console unless settings `databaseDebugLogs` is true. `data` is stored on the row when the line is persisted.

```python
app.logs.info("Notes", "Created", details=note["id"], data={"title": note["title"]})
```

## Realtime

`app.rt.notify_change()` wakes the database worker so it drains the change log. `add_hooks(entity)` and `drop_hooks(entity)` install or remove the database triggers or poll hooks for one table. `broadcast(event)` and `app.router.broadcast(event)` push an event to current SSE and WebSocket subscribers without waiting for the database worker.

`create_channel(body, opts=None)`, `publish_channel(name, payload, opts=None)`, and `delete_channel(name, opts=None)` manage process-local user channels. `body` needs `name` and may set `publish` / `subscribe` to `public`, `auth`, or `owner`. Optional `opts` may set `owner_entity` and `owner_id`. When those are omitted, the call uses the first admin, otherwise an in-process script identity. A failed call raises `MantisError`.

`app.router.sse` is the session manager:

| Member | Purpose |
|---|---|
| `broadcast(event)` | Fan out one event. |
| `session_count()` | Active SSE sessions. |
| `remove_session(client_id)` | Close one SSE session. |
| `is_running()` | Whether cleanup is running. |
| `ws_connection_count()` | Active WebSocket connections. |

Clients still connect through `GET /api/v1/realtime` and the WebSocket endpoint. See [Realtime](../realtime.md).

## Mailer

`app.mailer` sends SMTP mail. `configure(smtp)` accepts `host`, `port`, `user`, `password`, `from`, and `tls`. `apply_settings(configs)` reads the `smtp` object out of a full settings dict. `is_configured` reports whether a host is set. `config` is that SMTP dict with a non-empty password replaced by `"********"`.

| Method | Purpose |
|---|---|
| `send(to, subject, html="", text="")` | Deliver one message. |
| `send_test(to)` | Send the fixed "Hey, it works!" message. |
| `load_template(name, variables=None)` | Render a file from `templates_dir`. `variables` is a dict of strings. |
| `sent_messages()` | Messages captured by the mock transport (`host` `mock` or `localhost` port 0). Each item is `{to, subject, html, text}`. |
| `clear_sent_messages()` | Drop captured messages. |
| `check_rate_limit(email, max_per_hour=3)` | Record an attempt and return whether it is still allowed. |
| `clear_rate_limits()` | Reset the in-memory rate limit. |

`send` raises `MantisError` when SMTP is missing, the address is invalid, the rate limit trips, or delivery fails.

## Utils

`mantisbase.utils` mirrors the C++ helpers:

| Function | Purpose |
|---|---|
| `generate_time_based_id()` | Time-based id. |
| `generate_readable_time_id()` | Time-based id that stays readable. |
| `generate_short_id(length=16)` | Short random id. |
| `get_env(key, default="")` | Environment variable or default. |
| `sanitize_filename(name, max_len=50, id_len=12, separator="_")` | Unique filename. A disallowed extension raises `MantisError` with code 415. |
| `hash_password(password)` / `verify_password(password, stored_hash)` | Password hash used by auth entities. |
| `is_allowed_file_extension(extension)` | Upload allow-list check. Pass the extension with its dot, as in `.png`. |
| `safe_content_type(extension)` | MIME type for that extension, or `application/octet-stream` when it is unknown. |
| `str_to_bool(value)` | `true`, `1`, `on`, `yes` and their opposites. |
| `encode_name_sqid(name)` | Sqids payload for a schema, field, or settings name. At least 8 characters, stable across platforms. |
| `decode_name_sqid(encoded)` | Original name for a canonical payload, or `None`. Schema ids are `mbt_` plus this payload; field ids use `mbf_`; the settings row uses `mbs_`. |
