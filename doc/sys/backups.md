---
title: Backups and updates
description: Create backup archives and update the server.
group: ops
order: 350
label: Backups and updates
---

## Backups

Requires **admin authentication**. A caller who is not signed in receives **401**. A signed-in user who is not an admin receives **403**.

| Method | Endpoint | Description |
|--------|----------|-------------|
| POST | `/api/v1/sys/backups` | Create a consistent snapshot archive |
| GET | `/api/v1/sys/backups` | List backup jobs started by this process |
| GET | `/api/v1/sys/backups/:id` | Fetch one backup job |

POST copies the SQLite database with the online backup API (a consistent snapshot, not a raw copy of the WAL), then stores that database and the `files/` tree in a zip archive under `<dataDir>/backups/<id>.zip`.

```json
{
  "include_files": true,
  "include_logs": false,
  "background": false
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `include_files` | boolean | `true` | Store uploaded files under `files/` |
| `include_logs` | boolean | `false` | Include `mantis_logs.db` |
| `background` | boolean | `false` | Run on a background thread and return immediately |

Archives whose estimated size is above 64 MiB are always started in the background, so the request thread is not held for a large file tree. Set `MB_BACKUP_SYNC_LIMIT_BYTES` to change that threshold. Passing `"background": false` when the estimate is over the limit returns **413**. A second backup while one is running returns **409**.

A finished job returns **201**. A background job returns **202** with `"state": "running"`. Poll `GET /api/v1/sys/backups/:id` until `state` is `completed` or `failed`.

```bash
curl -X POST http://localhost:7070/api/v1/sys/backups \
  -H "Authorization: Bearer <admin-token>" \
  -H "Content-Type: application/json" \
  -d '{"include_files": true}'
```

The response `data.path` is the archive on the server. Restore is offline: stop the process, extract the zip into an empty data directory, and start again. Remove any leftover `mantis.db-wal` and `mantis.db-shm` from the previous database so SQLite does not replay them onto the snapshot. See [Command Line Usage](../cmd.md#backup).

Online backup is implemented for SQLite. Other engines return **400**.

## Updates

Requires **admin authentication**. A caller who is not signed in receives **401**. A signed-in user who is not an admin receives **403**.

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/sys/update` | Compare the running version with the latest GitHub release |
| POST | `/api/v1/sys/update` | Download that release and replace the running binary |

GET accepts `?pre=1` to include GitHub pre-releases. The `data` object includes `current_version`, `latest_tag`, `update_available`, `asset_name`, and `download_url`.

POST accepts an optional JSON body:

```json
{
  "pre": false,
  "force": false
}
```

When `update_available` is false and `force` is false, POST returns the check and leaves the binary unchanged. A successful replace sets `applied` and `restart_required` to true. Restart the process to run the new version.

Docker deployments should pull a newer image. POST returns **400** when the process is running in Docker. See [Command Line Usage](../cmd.md#update).

```bash
curl http://localhost:7070/api/v1/sys/update \
  -H "Authorization: Bearer <admin-token>"
```
