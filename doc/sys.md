---
title: System API
description: Admin endpoints for running and managing a MantisBase server.
group: ops
order: 330
label: System API
---

Most system endpoints are grouped under `/api/v1/sys/`. The health check is at `/api/v1/health`.

## In this section

- [Settings](sys/settings.md): Configure server settings, SMTP, and CORS.
- [Backups and updates](sys/backups.md): Create backup archives and update the server.
- [Metrics and logs](sys/monitoring.md): Scrape Prometheus metrics and search server logs.

## Health Check

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/health` | Readiness: database `SELECT 1` + writable data directory |

Returns `200` with `{"status":"OK"}` when ready, or `503` with `{"status":"unavailable","reason":"database"|"disk"}` when not. See [Healthcheck](healthcheck.md) for details.

## Admin Accounts

Admin account CRUD and authentication live under `/api/v1/sys/admins/`.

| Method | Endpoint | Description |
|--------|----------|-------------|
| POST | `/api/v1/sys/admins/login` | Admin login |
| POST | `/api/v1/sys/admins/refresh` | Refresh admin token |
| POST | `/api/v1/sys/admins/logout` | Admin logout |
| POST | `/api/v1/sys/admins/setup` | Create initial admin (first boot only) |
| GET | `/api/v1/sys/admins` | List admin accounts |
| GET | `/api/v1/sys/admins/:id` | Get admin account |
| POST | `/api/v1/sys/admins` | Create admin account |
| PATCH | `/api/v1/sys/admins/:id` | Update admin account |
| DELETE | `/api/v1/sys/admins/:id` | Delete admin account |
