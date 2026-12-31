---
title: Command line reference
description: Every mantisbase command, option, and environment variable.
group: ops
order: 310
label: Command line
---

MantisBase has a comprehensive CLI built on `argparse` for server management, admin accounts, JavaScript migrations, and schema operations. Extensions load from the scripts directory (`main.mb.js`). Python embedding can point at those same directories.

## Usage

```bash
mantisbase [global options] <subcommand> [subcommand options]
```

Only **one subcommand** may be used per invocation: `serve`, `admins`, `schema`, `migrate`, `backup`, or `update`.

---

## Global Options

These options can appear before the subcommand:

| Option | Alias | Description | Default | Env override |
|--------|-------|-------------|---------|--------------|
| `--migrations-dir <path>` | `--migrationsDir` | Migrations directory | `./migrations` | — |
| `--data-dir <path>` | `--dataDir` | Data storage directory | `./data` | — |
| `--public-dir <path>` | `--publicDir` | Static file directory | `./public` | — |
| `--scripts-dir <path>` | `--scriptsDir` | JavaScript extensions directory | `./scripts` | — |
| `--disable-scripting` | `--no-scripting` | Skip JavaScript VM init and script load at runtime | off | `MB_SCRIPTING_DISABLED=1` |
| `--dev` | | Enable verbose development logging | off | `MB_LOG_LEVEL` |
| `--automigrate` | | Write a JS migration after each schema change | on when `--dev` is set | `automigrate` setting |
| `--no-automigrate` | | Do not write migrations after schema changes | off | `automigrate` setting |
| `--db <type>` | | MbDatabase type (`sqlite3`, `postgresql`) | `sqlite3` | `MB_DATABASE_TYPE` |
| `--db-url <url>` | | MbDatabase connection string | *(empty)* | `MB_DATABASE_URL` |

When an environment variable is set, it overrides the matching CLI option. For logging, `MB_LOG_LEVEL` (`trace`, `debug`, `info`, `warn`, `critical`) overrides `--dev`. `--dev` and a `debug`/`trace` `MB_LOG_LEVEL` also turn automigrate on unless `--no-automigrate` or the `automigrate` setting overrides it.

---

## serve

Start the HTTP server.

```bash
mantisbase serve [--host=<host>] [--port=<port>] [--pool-size=<int>] [--skip-admin-setup] [--metrics]
```

| Option | Description | Default |
|--------|-------------|---------|
| `--host` | Bind address | `0.0.0.0` |
| `--port` | Listen port | `7070` |
| `--pool-size` | MbDatabase connection pool size (`--poolSize`) | `4` (sqlite3), `10` (postgresql) |
| `--skip-admin-setup` | Skip first-boot admin browser setup | off |
| `--metrics` | Expose `GET /api/v1/metrics` | off |

`MB_SKIP_ADMIN_SETUP=1` also skips admin setup (even without the flag). `MB_METRICS=1` exposes the metrics endpoint (even without `--metrics`). The endpoint stays **404** while both are off. See [System API — Metrics](sys/monitoring.md#metrics). `MB_DEMO=1` turns on the dashboard's [demo mode](api/dashboard.md#demo-mode).

| Env variable | Description |
|--------------|-------------|
| `MB_CORS_ORIGINS` | Comma-separated browser origins allowed for cross-origin API requests with credentials. Merged with `corsAllowedOrigins` from app settings. Requires a server restart to pick up changes (unlike PATCH settings). Example: `http://localhost:3000,https://app.example.com` |

See [System API — CORS](sys/settings.md#cross-origin-resource-sharing-cors) for runtime updates via settings PATCH.

SMTP credentials are not an environment variable. Set them in the admin dashboard at `/mb/settings`, with `PATCH /api/v1/sys/settings/config`, or from a startup script with `app.settings().set("smtp", ...)`. The mailer picks up the change immediately. See [System API — SMTP](sys/settings.md#smtp).

**Example:**

```bash
mantisbase serve --host=127.0.0.1 --port=7070
mantisbase --dev serve --port=8000
```

---

## admins

Manage admin accounts. Exactly **one** of `--add`, `--ls`, or `--rm` is required.

```bash
mantisbase admins --add <email> <password>
mantisbase admins --add                    # uses MB_DEFAULT_ADMIN_EMAIL/PASSWORD
mantisbase admins --ls
mantisbase admins --rm <email-or-id>
```

| Option | Description |
|--------|-------------|
| `--add <email> <password>` | Create a new admin user |
| `--ls` | List admin accounts |
| `--rm <identifier>` | Remove admin by email or id |

**Examples:**

```bash
mantisbase admins --add admin@example.com 'secure-password'
mantisbase admins --ls
mantisbase admins --rm admin@example.com
```

---

## schema

Manage entity schemas locally (without the HTTP API). Exactly **one** of `--ls`, `--rm`, `--add`, or `--update` is required.

```bash
mantisbase schema --ls
mantisbase schema --rm <entity>
mantisbase schema --add <json-file-or-string>
mantisbase schema --update <entity> <json-file-or-string>
```

| Option | Description |
|--------|-------------|
| `--ls` | List schemas in a table view |
| `--rm <entity>` | Drop entity schema and table |
| `--add <json>` | Create schema from JSON file or inline JSON |
| `--update <entity> <json>` | Update schema from JSON file or inline JSON |

**Examples:**

```bash
mantisbase schema --ls
mantisbase schema --add ./schemas/posts.json
mantisbase schema --update posts ./schemas/posts-v2.json
mantisbase schema --rm posts
```

---


## migrate

Exactly **one** of `apply`, `schema`, or `diff` is required.

```bash
mantisbase migrate apply [options]
mantisbase migrate schema [options]
mantisbase migrate diff [options]
```

### apply

Apply or rollback JavaScript migrations from the migrations directory. Exactly **one** of `--up` or `--down` is required.

Pending `*.js` files also apply automatically whenever the app starts, except during `migrate apply --down`. Each applied filename is logged.

```bash
mantisbase migrate apply --up
mantisbase migrate apply --down
mantisbase migrate apply --down --id 001_users
```

| Option | Description |
|--------|-------------|
| `--up` | Apply pending sorted `*.js` migration files from `--migrations-dir` |
| `--down` | Roll back the last applied migration |
| `--id <id>` | With `--down`, roll back this migration id (filename or stem). It must be the last applied migration. |

Applied filenames are stored in the `mb_migrations` system table. Re-running `--up` skips files that already ran.

Each file calls `migrate(up, down?)`. Use `app.schemas.create` / `update` / `drop` for entity tables and `app.db().query` for data SQL. If `down` is omitted, `--down` fails and does not change the database.

```js
migrate(function (app) {
    app.schemas.create({
        name: "posts",
        type: "base",
        fields: [{ name: "title", type: "string", required: true }],
        rules: { list: { mode: "public" }, get: { mode: "public" }, add: { mode: "auth" }, update: { mode: "auth" }, delete: { mode: "auth" } }
    });
    app.db().query("UPDATE posts SET title = 'untitled' WHERE title = ''");
}, function (app) {
    app.schemas.drop("posts");
});
```

JavaScript migrations require scripting. If Duktape is compiled out or disabled at runtime, `migrate` fails.

`--down` of an id that was not applied is an error and does not drop tables. After `--down`, the next normal start reapplies the file unless it is removed.

JSON remains the format for `POST /api/v1/schemas` and `migrate schema` dump/restore.

**Example:**

```bash
mantisbase --migrations-dir=./db/migrations migrate apply --up
mantisbase --migrations-dir=./db/migrations migrate apply --down
```

### schema

Create or load schema dump from a given .json file. Exactly **one** of `--to` or `--from` is required.

```bash
mantisbase migrate schema --to <file.json>
mantisbase migrate schema --from <file.json>
```

> NB: `file.json` can be an absolute path or a relative path.  


| Option   | Description                                |
|----------|--------------------------------------------|
| `--to`   | Dump current schema to `<file.json>`       |
| `--from` | Load schema from the provided `<file.json>` |

**Example:**

```bash
mantisbase migrate schema --to 123.json
mantisbase migrate schema --from /path/to/123.json
```

### diff

Compare the live non-system schemas with the previous snapshot and write the next numbered `*.js` migration.

```bash
mantisbase migrate diff
mantisbase migrate diff --name add_posts_body
mantisbase migrate diff --from ./previous-schemas.json --allow-destructive
```

| Option | Description |
|--------|-------------|
| `--name <stem>` | Filename stem after the numeric prefix (default: `diff`) |
| `--from <file>` | Previous schema JSON. Accepts a `migrate schema --to` dump or a raw schema array |
| `--allow-destructive` | Write the file even when an entity or field was dropped |

The previous snapshot defaults to `migrations/.mb_schema_snapshot.json`. The first run treats every current entity as a create. After a successful write, that snapshot is updated and the new filename is recorded in `mb_migrations`, because the source database already matches the generated schema.

Copy the `.js` file to another deployment and run `migrate apply --up` there. Dropping an entity or a field fails unless `--allow-destructive` is set.

When automigrate is on, each schema create, update, or drop writes that next file automatically. Automigrate defaults to on in debug/`--dev` mode and can also be set with `PATCH /api/v1/sys/settings/config` `{ "automigrate": true }`. Applying a JS migration does not write a second file. The generated file is recorded as applied on the source database.

**Example:**

```bash
# On the source instance, after creating or editing schemas
mantisbase migrate diff --name posts

# Or keep writing those files as schemas change
mantisbase --automigrate serve

# On another instance that still has the old tables
mantisbase migrate apply --up
```

---

## backup

Write a consistent snapshot of the SQLite database and the uploaded files. The command uses SQLite's online backup API, so it is safe to run while the server is accepting writes. The archive does not include a live WAL file.

```bash
mantisbase backup --out <file.zip> [--with-logs] [--no-files]
```

| Option | Description |
|--------|-------------|
| `--out <file.zip>` | Archive to write. Required |
| `--with-logs` | Include `mantis_logs.db` |
| `--no-files` | Omit `files/` |

`--data-dir` selects the data directory, the same as the other commands. Online backup is SQLite only.

**Example:**

```bash
mantisbase --data-dir ./data backup --out ./mantis-backup.zip
mantisbase backup --out ./mantis-backup.zip --with-logs
```

### Restore

Restore while the process is stopped. A live restore is not supported.

1. Stop `mantisbase`.
2. Move the current data directory aside.
3. Create a new data directory and extract the archive into it.
4. Start `mantisbase` against that directory.

The archive contains `backup.json`, a standalone `mantis.db`, and `files/` when the backup included uploads. `mantis_logs.db` is present only when `--with-logs` (or `"include_logs": true` on the API) was used.

Do not leave an old `mantis.db-wal` or `mantis.db-shm` next to the restored `mantis.db`. SQLite would replay that WAL onto the snapshot. Extracting into an empty data directory avoids that.

```bash
mkdir -p /tmp/mantis-restore
unzip ./mantis-backup.zip -d /tmp/mantis-restore
mantisbase --data-dir /tmp/mantis-restore serve
```

---

## update

Check GitHub Releases for a newer MantisBase build, download the zip for this OS and CPU, and replace the current binary.

```bash
mantisbase update --check
mantisbase update
mantisbase update --yes
```

| Option | Description |
|--------|-------------|
| `--check` | Report the current and latest versions without downloading |
| `--pre` | Consider GitHub pre-releases as well as stable releases |
| `--force` | Download and replace even when the running version is not older |
| `--yes` | Apply without a confirmation prompt |
| `--json` | Print the check (and apply result) as JSON. Apply still requires `--yes` |
| `--target <path>` | Replace this file instead of the running executable |

The command talks to `https://api.github.com/repos/allankoechke/mantisbase/releases`. Set `GITHUB_TOKEN` or `MB_GITHUB_TOKEN` if GitHub rate-limits the check. `MB_UPDATE_REPO` and `MB_UPDATE_GITHUB_API` override the repository and API base.

`update` does not open the database, so it can run while `serve` is stopped or while another process holds the data directory. After a successful replace, restart the server to run the new version.

A source build whose version is newer than the latest GitHub release reports that it is up to date. Use `--force` to install the latest published binary anyway.

Docker images should pull a newer tag instead of replacing the binary inside the container. Apply fails when `/.dockerenv` is present or `MB_IN_DOCKER` is set.

**Example:**

```bash
mantisbase update --check
mantisbase update --yes
mantisbase update --pre --check --json
```

---

## See Also

* [Quick Start](QuickStart.md)
* [Embedding MantisBase](embedding.md)
* [REST API Reference](api.md)
* [Authentication API](auth.md)
