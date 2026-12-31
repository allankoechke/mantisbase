---
title: Health check
description: Check whether a MantisBase server is ready to serve requests.
group: ops
order: 370
label: Health check
---

`GET /api/v1/health` is a **readiness** probe: the process answers only after the database and data directory look usable. Use it for Docker `HEALTHCHECK`, Kubernetes `readinessProbe`, and load balancers so traffic is not routed to an instance that cannot serve requests.

---

## Endpoint

```
GET /api/v1/health
```

---

## Checks

On each request the handler:

1. Verifies the **data directory** exists and is writable (creates and removes a short-lived probe file). Failure reason: `disk`.
2. Runs **`SELECT 1`** against the database with a short timeout (about 1s). For SQLite this uses a dedicated connection so a locked database cannot hang for the pool’s 30s busy timeout. Failure reason: `database`.

Paths and connection strings are never returned in the response body.

---

## Response

**Healthy** — HTTP `200 OK`:

```json
{
  "status": "OK"
}
```

**Not ready** — HTTP `503 Service Unavailable`:

```json
{
  "status": "unavailable",
  "reason": "database"
}
```

`reason` is one of `database` or `disk`.

---

## Example

```bash
curl -i http://localhost:7070/api/v1/health
```

---

## Usage

- Docker / Compose health checks
- Kubernetes `readinessProbe` (and optionally `livenessProbe` if you want the same bar)
- Load balancer health checks

Process counters for hub sizing are a separate scrape. Enable `GET /api/v1/metrics` with `MB_METRICS=1` or `mantisbase serve --metrics`. See [Metrics](sys/monitoring.md#metrics).

**Example Docker health check:**

The published image already ships this probe. It uses `wget` (present in the image) against the container port `8080`:

```dockerfile
HEALTHCHECK --interval=30s --timeout=3s --start-period=10s --retries=3 \
  CMD wget -q --tries=1 -O /dev/null http://127.0.0.1:8080/api/v1/health || exit 1
```

**Example Kubernetes readiness probe:**

```yaml
readinessProbe:
  httpGet:
    path: /api/v1/health
    port: 7070
  initialDelaySeconds: 5
  periodSeconds: 10
  timeoutSeconds: 3
  failureThreshold: 3
```
