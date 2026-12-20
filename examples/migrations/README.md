# Schema migrations

MantisBase migration files are PocketBase-style JavaScript applied in sorted filename order from a migrations directory.

## How it works

1. Place numbered `*.js` files in a directory (e.g. `001_users.js`, `002_posts.js`).
2. Each file calls `migrate(up, down?)` once. Use `function (app)` callbacks. `up` is required. `down` is required only to roll back.
3. Pending files apply automatically when the app starts. You can also run `mantisbase --migrations-dir=./migrations migrate apply --up`.
4. Run `mantisbase --migrations-dir=./migrations migrate apply --down` to reverse the last applied file.

Inside `up` and `down`, `app.schemas.create`, `app.schemas.update`, and `app.schemas.drop` change entity tables, stored schema JSON, and API routes. Use `app.db().query(...)` for data SQL. Each file runs in one database transaction.

JSON remains the format for `POST /api/v1/schemas` and `migrate schema` dump/restore.

To capture live schema edits as the next JS file:

```bash
mantisbase --migrations-dir=./migrations migrate diff --name posts
```

That writes `NNN_posts.js` with matching `up` and `down` callbacks. Copy the file to another deployment and apply it there. With `--automigrate` (on by default in debug/`--dev`), schema create/update/drop writes that file automatically. The `automigrate` setting can turn this on or off. See [CLI migrate](../../doc/cmd.md#diff).

JavaScript migrations require a build with scripting enabled. `--disable-scripting` makes `migrate` fail.

After `--down`, the next normal start reapplies the file unless you remove it.

## Apply bundled migrations

From this directory:

```bash
# Copy migrations to your project, or run from repo examples path
mantisbase --migrations-dir=./examples/migrations migrate apply --up
```

Apply order: `001_users.js` → `002_posts.js`. Starting `mantisbase serve` with that directory also applies pending files.

## Dump and restore

Use `migrate schema` to snapshot or restore all non-system schemas:

```bash
# Dump current schemas to a file
mantisbase migrate schema --to ./backup-schemas.json

# Restore schemas from dump (creates tables)
mantisbase migrate schema --from ./backup-schemas.json
```

See [`dump-restore.sh`](dump-restore.sh) for a scripted workflow.

## Docker

Mount migrations read-only (see [`../deployment/docker-compose.postgres.yaml`](../deployment/docker-compose.postgres.yaml)):

```yaml
volumes:
  - ./examples/migrations:/mb/migrations:ro
```

## Next steps

- [CLI Reference](../../doc/cmd.md#migrate)
- [Scripting](../../doc/scripting.md)
- [Deployment](../deployment/) — production setup with migrations volume
