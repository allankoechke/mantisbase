# JavaScript scripting

Custom HTTP routes and database queries via Duktape (`main.mb.js`).

**Requires:** MantisBase built with `MB_SCRIPTING_ENABLED=ON`.

## Setup

1. Copy scripts to your server scripts directory (default: `./scripts` next to the binary):

```bash
mkdir -p ./scripts
cp examples/07-scripting/scripts/main.mb.js ./scripts/
```

Or with Docker, mount the folder:

```bash
docker run -v $(pwd)/examples/07-scripting/scripts:/mb/scripts:ro ...
```

2. Start server with scripting enabled:

```bash
mantisbase --scriptsDir=./scripts serve
```

For editor autocompletion, copy the type definitions next to your scripts:

```bash
cp ../../mantisbase.d.ts ./scripts/
```

To disable scripting at runtime (even when compiled in):

```bash
mantisbase --disable-scripting serve
# or: MB_SCRIPTING_DISABLED=1 mantisbase serve
```

## Test custom route

```bash
curl http://localhost:7070/api/v1/custom/health
```

Expected: `{"status":"ok","source":"script"}`

Shorthand routes and redirects from the same script:

```bash
curl http://localhost:7070/api/v1/custom/ping
curl -X POST http://localhost:7070/api/v1/custom/echo
curl -i http://localhost:7070/api/v1/custom/health-old  # 302 -> /api/v1/custom/health
```

## Next steps

- [Scripting Guide](../../doc/scripting.md) — `require`
- [Routes and middleware](../../doc/scripting/routes.md) — router, middlewares, request/response API
- [Workers and HTTP client](../../doc/scripting/workers.md) — `requests`, `workers`
- [Example scripts](./scripts/main.mb.js)
