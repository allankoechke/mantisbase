# MantisBase — Agent Guide

MantisBase is a self-hosted C++20 BaaS. Define JSON entity schemas and get instant REST CRUD, query/expand/batch, JWT auth, SSE and WebSocket realtime, file uploads, and an admin dashboard at `/mb`. Extend a running server and write migrations in JavaScript (`scripts/main.mb.js`, `migrations/*.js`). Python embedding is secondary and can load those same scripts.

## Start here (vibecoding)

1. Browse copy-paste examples: [`examples/README.md`](examples/README.md)
2. Run `./mantisbase serve` (or Docker)
3. Create admin at `http://localhost:7070/mb`
4. Apply a schema from `examples/` and test with curl scripts

## Cursor skills

Project skills in `.cursor/skills/` guide AI-assisted backend building:

| Skill | Use for |
|-------|---------|
| `mantisbase-vibecode` | End-to-end workflow |
| `mantisbase-schemas` | MbEntity schemas, FK, migrations |
| `mantisbase-auth` | Login, tokens, API keys |
| `mantisbase-access-rules` | Permissions and 401/403 debugging |
| `mantisbase-realtime-files` | SSE and file uploads |

## Key paths

- API base: `/api/v1/`
- Schemas: `POST /api/v1/schemas` (admin)
- Entities: `/api/v1/entities/{name}`
- Batch: `/api/v1/batch/entities/{name}`
- MbAuth: `/api/v1/auth/{entity}/login`
- Realtime: `/api/v1/realtime` and `/api/v1/realtime/ws`
- JavaScript extensions: `scripts/main.mb.js`
- JavaScript migrations: `migrations/*.js`

## Documentation

- [Quick Start](doc/QuickStart.md)
- [API Reference](doc/api.md)
- [Schemas](doc/schemas.md)
- [Query and batch](doc/query.md)
- [Realtime](doc/realtime.md)
- [System API](doc/sys.md)
- [Authentication](doc/auth.md)
- [API keys](doc/auth/api-keys.md)
- [Access Rules](doc/rules.md)
- [Rule expressions](doc/rules/expressions.md)
- [JavaScript extensions](doc/scripting.md)
- [Migrations](doc/scripting/migrations.md)
- [HTTP SDKs](doc/sdk.md)

For C++ core development, see [CONTRIBUTING.md](CONTRIBUTING.md).
