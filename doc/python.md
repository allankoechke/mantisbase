---
title: Embed MantisBase in Python
description: Run the MantisBase engine inside a Python process.
group: embed
order: 400
label: Python embedding
---

Python bindings are the secondary embedding path. They put the MantisBase server in a process and expose the same services the C++ API does: routing, SQL, entity CRUD, schemas, auth, files, settings, logs, realtime, and mail. JavaScript is the first-class surface for custom routes, hooks, and migrations. A Python app can register its own routes, and it can also set `scripts_dir` to load the same `main.mb.js` and `migrations/*.js` files the binary uses.

```bash
pip install mantisbase
```

Published wheels cover CPython 3.10–3.14 on Linux (x86-64 and aarch64), Windows x86-64, and macOS Apple Silicon (arm64). Windows ARM64 wheels start at 3.11. Each wheel vendors `libmantisbase`, so `pip install` is enough to import it. Python 3.9 and Intel Macs can build the extension from source and have no published wheel.

`start()` refuses to serve in production when `MB_JWT_SECRET` is empty: the process exits. For local use pass `dev=True`. For anything else pass `secret_key` (or export `MB_JWT_SECRET` before creating the app).

```python
import mantisbase

app = mantisbase.App(port=8080, data_dir="./data", dev=True)

app.create_schema({
    "name": "notes",
    "type": "base",
    "fields": [
        {"name": "title", "type": "string", "required": True},
        {"name": "body", "type": "string"},
    ],
    "rules": {
        "list": {"mode": "public"},
        "get": {"mode": "public"},
        "add": {"mode": "auth"},
        "update": {"mode": "auth"},
        "delete": {"mode": ""},
    },
})


@app.router.get("/notes/{id}")
def read_note(req, res):
    note = app.entity("notes").read(req.path_param("id"))
    if note is None:
        res.json(404, {"error": "Note not found"})
        return
    res.json(200, note)


@app.router.post("/notes", middlewares=[mantisbase.middlewares.get_auth_token()])
def create_note(req, res):
    created = app.entity("notes").create(req.json())
    res.json(201, created)


app.start()
```

Handler arguments are `MbRequest` and `MbResponse`. `Router`, `MantisRequest`, `MantisResponse`, and `Database` are aliases of `MbRouter`, `MbRequest`, `MbResponse`, and `MbDatabase`.

Failures from the C++ layer raise `mantisbase.MantisError` (a subclass of `Exception`). `code` is the HTTP-style status and `description` is the longer detail, which may be empty.

```python
try:
    app.entity("nope")
except mantisbase.MantisError as exc:
    print(exc.code, exc)
```

## In this section

- [Routes in Python](python/routes.md): Handle HTTP requests and middleware in Python.
- [Data and auth in Python](python/data.md): Use the database, entities, and auth from Python.
- [Services in Python](python/services.md): Use files, settings, logs, realtime, and mail from Python.

## App

```python
app = mantisbase.App(
    port=8080,
    host="127.0.0.1",
    data_dir="./data",
    db_type="sqlite3",          # or "postgresql"
    db_url="",
    public_dir="./public",
    scripts_dir="./scripts",
    templates_dir="./templates",
    migrations_dir="./migrations",
    pool_size=2,
    dev=True,
    skip_admin_setup=False,
    secret_key="replace-me",    # exported as MB_JWT_SECRET before startup
)
```

Keyword names are snake_case. Any other keyword is ignored.

| Member | Meaning |
|---|---|
| `start(blocking=True)` | Run the HTTP server. `blocking=False` runs it on a background thread. |
| `stop()` / `close()` | Stop the server and join the background thread. |
| `quit(code=0, reason="Something went wrong!")` | Stop the server, then terminate the process with `std::exit`. |
| `entity(name)` | `Entity` for a table in the schema cache. A missing table or an invalid name raises `MantisError`. |
| `has_entity(name)` | Whether that table is in the schema cache. |
| `create_schema(schema)` | Create a table from a schema dict (same shape as `POST /api/v1/schemas`). Returns `{id, schema, created, updated}`. A duplicate name raises `MantisError`. |
| `list_schemas(opts=None)` | Table rows, each `{id, schema, created, updated}`. `opts` matches the C++ list options. |
| `get_schema(table_id)` | One table row by id. |
| `update_schema(table_id, schema)` | Merge a schema patch and return the updated row. |
| `drop_schema(table_id)` | Drop a table. Returns `None`. |
| `table_exists(name)` | Whether the table is stored. |
| `validate_schema(schema)` | `None` when the schema is valid, otherwise the error string. |
| `snowflake_id()` | Next Snowflake id string. |
| `open_admin_dashboard()` | Open the admin UI in the default browser. |
| `router`, `db`, `settings`, `auth`, `files`, `logs`, `rt`, `mailer` | Service objects. Holding one keeps the `App` alive. |
| `host`, `port`, `pool_size` | Read/write. Changes after `start()` do not rebind the listener or the pool. |
| `public_dir`, `data_dir`, `scripts_dir`, `templates_dir`, `migrations_dir` | Read/write paths. |
| `skip_admin_setup` | Read/write. |
| `db_type`, `dev_mode`, `secret_key`, `version` | Read-only. `db_type` is `sqlite3` or `postgresql`. |
| `scripting_disabled` | Read-only CLI flag. The constructor never sets it, so it stays false. Export `MB_SCRIPTING_DISABLED=1` before `start()` to skip JavaScript loading. That variable does not change this property. |
| `uptime_seconds` | Seconds since the app object was created. |

`mantisbase.version()` returns the same version string.

Schema JSON matches the REST schema body. See [Schemas](schemas.md) for field types, rules, and indexes. Field keys include `hidden` (omit from responses), `writable` (`false` rejects client writes), type `password` (always hidden, stored as a bcrypt hash), type `secret` (encrypted at rest, returned as `********`), and type `file` (`multiple` stores several names; modifiers `name+` / `name-` add or drop names).

## JavaScript scripts

`start()` loads JavaScript from `scripts_dir` the same way the binary loads `--scriptsDir`. Put custom routes and hooks in `main.mb.js`, and keep schema history in `migrations_dir` as `*.js` files. Those files are documented in the [Scripting Guide](scripting.md) and the [CLI Reference](cmd.md). A Python-only app can leave `scripts_dir` empty and register routes on `app.router`. Export `MB_SCRIPTING_DISABLED=1` before `start()` to skip the JavaScript VM.

## Threading

Route handlers run on MantisBase worker threads. The GIL is acquired around each Python handler, middleware, and callback, and released around database and filesystem work. Python handlers therefore serialize on the GIL the same way a Flask threaded server does.

Do not call `stop()` from inside a handler on the server thread that is running that handler. Call it from another thread, or from the thread that called a non-blocking `start()`.

## Editor hints

`import mantisbase` loads the nanobind extension. The wheel also ships `mantisbase.pyi` next to that extension. mypy and Pyright use the stub, including `App`'s constructor arguments and `MantisError.code` / `MantisError.description`. `mantisbase.utils` and `mantisbase.middlewares` are typed as attributes of the module.

`help()` and `function.__doc__` still show the runtime signature nanobind writes, for example `start(self, blocking: bool = True) -> None`. Prose beyond that signature is attached to `version`, `App.quit`, `router.redirect`, `router.broadcast`, `request.parse_form`, `mailer.configure`, `mailer.apply_settings`, `middlewares.get_auth_token`, and `middlewares.env_gate`.

`App(...)` is bound as `**kwargs`, so `help(App)` does not list `port`, `host`, or `data_dir`. Those names are in the stub. Unknown keywords are ignored. Parameter descriptions live on this page.

## Building from source

The wheel links the MantisBase shared library. Build and install that library first (`cmake --install` is required; a plain build does not install it):

```bash
cmake -B build -DMB_BUILD_SHARED_LIB=ON
cmake --build build
cmake --install build --prefix ./install

pip install -e bindings/python \
  --config-settings=cmake.define.CMAKE_PREFIX_PATH=$PWD/install
```

At runtime the loader must find the shared library next to that prefix:

- Linux: `libmantisbase.so`, for example `export LD_LIBRARY_PATH=$PWD/install/lib`
- macOS: `libmantisbase.dylib`, for example `export DYLD_LIBRARY_PATH=$PWD/install/lib`
- Windows: `libmantisbase.dll` on `PATH`

The extension needs CMake >= 3.22, a C++20 compiler, and Python >= 3.9. `nanobind` and `scikit-build-core` are fetched by pip. `pip install mantisbase` on a Python outside the published wheel set (3.10–3.14, Windows ARM64 from 3.11) builds the sdist, which does not compile the C++ engine. Install the shared library first, as above, or use a Python that has a wheel. Wheel production is described in `.github/workflows/bindings-python.yml`.
