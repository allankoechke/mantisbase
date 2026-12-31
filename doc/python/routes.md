---
title: Routes in Python
description: Handle HTTP requests and middleware in Python.
group: embed
order: 410
label: Python routes
---

## Router

Paths use `{param}` placeholders. Pass a handler, or omit it and use the method as a decorator. `middlewares` is a callable, a `Middleware`, or a list of either.

A handler may take `(req, res)`, `(req)`, or no arguments. A return value other than `None` is sent as JSON with status 200. Call `res.json(status, data)` when the status is not 200, or when the handler writes the response itself; that return should stay `None`.

A Python middleware is `(req, res) -> bool`. Return `True` or `None` to continue. Return `False` after writing the response to stop the chain. An exception becomes HTTP 500 `{"error": "..."}` and stops the chain.

| Method | Purpose |
|---|---|
| `get` / `post` / `put` / `patch` / `delete` | Register one verb. |
| `add_route(method, path, handler=None, middlewares=None)` | Same, with the verb as a string (`GET`, `POST`, `PUT`, `PATCH`, `DELETE`). |
| `redirect(source, destination, status=302, methods=None)` | Redirect a path with no handler. `methods` defaults to `["GET"]`. Pass `[]` to allow every method. |
| `broadcast(event)` | Push a JSON-compatible event to SSE and WebSocket subscribers. |
| `is_running` | Whether the listener is up. |
| `sse` | `Sse` manager. |

```python
@app.router.get("/hello")
def hello():
    return {"message": "Hello, World!"}

@app.router.put("/notes/{id}", middlewares=[
    mantisbase.middlewares.get_auth_token(),
    mantisbase.middlewares.require_admin(),
])
def replace_note(req, res):
    updated = app.entity("notes").update(req.path_param("id"), req.json())
    res.json(200, updated)

app.router.redirect("/old", "/notes/1", status=301, methods=["GET", "POST"])
```

`req` and `res` are only valid for the duration of the handler or middleware that received them.

### middlewares

`mantisbase.middlewares` builds the C++ middleware used by the HTTP API:

| Factory | Effect |
|---|---|
| `get_auth_token()` | Read `Authorization: Bearer` or the `mb_token` cookie onto the request. |
| `hydrate_context()` | Attach request metadata for later rules. |
| `resolve_schema()` | Resolve `:schema_name_or_id`. |
| `resolve_entity()` / `resolve_auth_entity()` | Resolve `:entity_name` to a normal or auth entity. |
| `reject_view_mutations()` | Block writes to view entities. |
| `has_entity_access()` / `has_access(entity)` | Enforce the entity access rule. |
| `require_guest()` | Allow only unauthenticated requests. |
| `require_admin()` | Allow only an admin session. |
| `require_entity(entity)` | Allow only that auth entity. |
| `require_admin_or_entity(entity)` | Allow an admin or that entity. |
| `require_expr(expr)` | Allow when the access expression is true. |
| `settings_gate(key)` | 503 when that settings flag is truthy. |
| `env_gate(name, block_when_truthy=True)` | 503 when the environment variable's truth matches. |
| `rate_limit(max_requests, window_seconds, by_user=False)` | 429 when the window is exhausted. `by_user=True` keys on the authenticated id and falls back to the client IP. |

Calling a `Middleware` as `mw(req, res)` returns `True` when the chain should continue.

## Request

| Member | Returns |
|---|---|
| `method`, `path` | Verb and path. |
| `path_param(name)`, `has_path_param(name)`, `has_path_params()` | Route placeholders. |
| `query_param(name)`, `has_query_param(name)` | Query string. Missing values are `""`. |
| `header(name, default="")`, `has_header(name)` | Headers. `hasHeader` is the same check. |
| `cookie(name)` | One cookie, or `""`. |
| `bearer_token()` | Token after `Bearer `. |
| `auth_token()` | Bearer token, otherwise the `mb_token` cookie. |
| `body()` | Raw body text. |
| `json()` | Parsed JSON body. Malformed JSON raises `MantisError` 400. |
| `is_multipart()` | `True` for `multipart/form-data`. |
| `form_data()` | List of `{name, filename, content_type, content}`. `content` is `str` when it is UTF-8, otherwise `bytes`. |
| `file_metadata()` | File metadata dict after `parse_form`. |
| `parse_form(entity)` | Map multipart fields onto an entity. No-op for JSON. |
| `write_files(entity)` / `undo_files(entity)` | Store or roll back uploaded files for that entity name. |
| `apply_file_field_modifiers(entity, existing=None)` | Apply `field+` / `field-` gallery modifiers on the parsed body. Pass the existing record on PATCH. |
| `remote_addr`, `remote_port`, `local_addr`, `local_port` | Peer and local socket. |
| `is_guest()`, `is_admin()`, `is_user()` | Auth flags set by auth middleware. |
| `has_key(key)`, `get(key)`, `get_or(key, default)`, `set(key, value)` | Per-request attributes. `set` stores a JSON value. `get` reads JSON values and plain strings, bools, and numbers left by C++ middleware (including `auth` and `verification`). |

```python
@app.router.post("/upload/{entity}")
def upload(req, res):
    entity = app.entity(req.path_param("entity"))
    req.parse_form(entity)
    req.write_files(entity.name)
    res.json(200, req.file_metadata())
```

## Response

| Member | Effect |
|---|---|
| `json(status, data)` | JSON body. `data` must be JSON-compatible. |
| `text(status, body)` / `html(status, body)` | Text or HTML. |
| `send(status, data="", content_type="text/plain")` | Body plus content type. |
| `empty(status=204)` | No body. |
| `redirect(url, status=302)` | Redirect this response. This is not `router.redirect`. |
| `set_header(name, value)`, `header(name, default="")`, `has_header(name)` | Response headers. |
| `set_content(body, content_type)` | Body and content type without a status change. |
| `set_file(path, content_type=None)` | Stream a file from disk. |
| `set_auth_cookie(token, max_age)` / `clear_auth_cookie()` | HttpOnly `mb_token` cookie. |
| `status`, `body` | Read/write status code and body. |
| `location` | `Location` header. |
