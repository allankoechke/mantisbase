<p align="center">
  <img src="assets/mantisbase-banner-slim.png" alt="MantisBase" width="100%" />
</p>

> **v0.5.x development tree.** This branch includes the unreleased 0.5 changes. For previous stable **v0.4.10**, use GitHub branch [`0.4.x`](https://github.com/allankoechke/mantisbase/tree/0.4.x).

<!-- Hero GIF: replace the line below with the actual GIF once recorded -->
<!-- <img src="assets/demo.gif" alt="MantisBase Admin Dashboard Demo" width="100%" /> -->

<p align="center">

[![CI](https://github.com/allankoechke/mantisbase/actions/workflows/ci.yml/badge.svg)](https://github.com/allankoechke/mantisbase/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/allankoechke/mantisbase)](https://github.com/allankoechke/mantisbase/releases)
[![License: MIT](https://img.shields.io/github/license/allankoechke/mantisbase)](LICENSE)
[![Docker Pulls](https://img.shields.io/docker/pulls/allankoech/mantisbase)](https://hub.docker.com/r/allankoech/mantisbase)
[![Discussions](https://img.shields.io/github/discussions/allankoechke/mantisbase)](https://github.com/allankoechke/mantisbase/discussions)
[![Discord](https://img.shields.io/badge/Discord-join-5865F2?logo=discord&logoColor=white)](https://discord.gg/9437XTKRvN)
[![Ask DeepWiki](https://deepwiki.com/badge.svg)](https://deepwiki.com/allankoechke/mantisbase)

</p>

**MantisBase is a self-hosted C++20 BaaS — one binary gives you instant REST APIs, authentication, realtime SSE and WebSocket, file uploads, and a web admin dashboard.**

Perfect for embedded devices, desktop apps, or standalone servers. No runtime dependencies.

<p align="center">
  <img src="assets/mantisbase-banner.png" alt="MantisBase admin dashboard" width="100%" />
</p>

---

## Quick Start

**1. Run it**

```bash
# Option A: Download a 0.5 release binary when published, or the latest tag
wget https://github.com/allankoechke/mantisbase/releases/latest/download/mantisbase_linux-x86_64.zip
unzip mantisbase_linux-x86_64.zip
./mantisbase serve

# Option B: Docker (one-liner)
docker run -p 7070:8080 allankoech/mantisbase
```

The server starts on `http://localhost:7070` with the API at `/api/v1/` and admin dashboard at `/mb`.

**2. Create your admin account**

Visit `http://localhost:7070/mb` to create your admin credentials via the dashboard, or use the CLI:

```bash
./mantisbase admins --add admin@example.com your_strong_password
```

**3. Build your backend**

Create entities (tables) from the admin dashboard or via the REST API — endpoints are generated instantly.

```bash
# Example: list records from an entity you created
curl http://localhost:7070/api/v1/entities/posts
```

That's it — you have a full backend with auth, realtime, and file uploads in under a minute.

Extend that binary with JavaScript in `scripts/main.mb.js`, and keep schema history in `migrations/*.js`. Python can embed the same server on its own, and it can load those JavaScript files when you want both. Call the HTTP API from apps with the [HTTP SDKs](doc/sdk.md) (`npm install mantisbase-sdk`, `pip install mantisbase-sdk`).

---

## Why MantisBase?

| Feature | MantisBase | PocketBase | Supabase | Firebase |
|---|---|---|---|---|
| Language | C++20 | Go | Elixir/Postgres | Proprietary |
| Single binary | ✅ | ✅ | ❌ | ❌ |
| Self-hosted | ✅ | ✅ | ✅ | ❌ |
| Embeddable in C++ | ✅ | ❌ | ❌ | ❌ |
| Realtime (SSE + WebSocket) | ✅ | ✅ | ✅ | ✅ |
| Admin dashboard | ✅ | ✅ | ✅ | ✅ |
| MbAuth & access rules | ✅ | ✅ | ✅ | ✅ |
| File uploads | ✅ | ✅ | ✅ | ✅ |
| Open source | MIT | MIT | Apache 2.0 | ❌ |

---

## Features

- **Auto-generated REST APIs** — create a table, get CRUD, query, expand, and batch endpoints instantly → [API Reference](doc/api.md)
- **Built-in authentication** — JWT login (password or email one-time code), refresh, logout, and token verify → [MbAuth API](doc/auth.md)
- **Access control rules** — public, auth, or custom expression-based permissions → [Access Rules](doc/rules.md)
- **Realtime updates** — SSE and WebSocket streams, plus user channels (SQLite & PostgreSQL) → [Realtime](doc/realtime.md)
- **Admin dashboard** — Svelte UI at `/mb` for schemas, records, users, and files → [Quick Start](doc/QuickStart.md)
- **File uploads** — catalog-backed `file` fields, protected downloads, and gallery updates → [File Handling](doc/files.md)
- **JavaScript extensions** — first-class custom routes, hooks, `require`, workers, and `*.js` migrations → [Scripting Guide](doc/scripting.md)
- **Metrics and backups** — Prometheus scrape, health readiness, and snapshot archives → [System API](doc/sys.md)
- **Embeddable** — use as a C++ library in your own application → [Embedding Guide](doc/embedding.md)
- **Python** — secondary embedding: drive the same server from Python, or load the JavaScript scripts when you want them → [Python Bindings](doc/python.md)
- **Self-update** — check GitHub Releases and replace the binary with `mantisbase update` → [CLI Reference](doc/cmd.md#update)

## Breaking changes vs v0.4.10

- MySQL support is removed. Use SQLite or PostgreSQL.
- CLI migrations are JavaScript files (`*.js`), not JSON.
- Schema ids are Sqids strings.
- File fields use `file` with an optional `multiple` flag instead of `files`.
- PATCH keeps omitted file fields; send `gallery+` / `gallery-` to add or remove items.
- `hidden`, `password`, and `secret` change list and get response shapes.
- File GET requires a catalog row. Uploads whose bytes do not match the extension return **415**.
- Admin UI is the Svelte app at `/mb`. Realtime sessions have outbound caps.
- JavaScript extensions load `scripts/main.mb.js`. Rename a remaining `index.mantis.js` entry to that name.

![MantisBase Admin Dashboard](assets/mantisbase-admin.png)

---

## Configuration

MantisBase supports SQLite (default) and PostgreSQL, with all options configurable via CLI flags or environment variables:

```bash
# Custom port and host
mantisbase serve --port 8080 --host 0.0.0.0

# Use PostgreSQL instead of SQLite
mantisbase --db postgresql --db-url "dbname=mydb host=localhost user=postgres password=pass" serve

# Development mode (verbose logging, relaxed JWT defaults)
mantisbase --dev serve
```

Set `MB_JWT_SECRET` in production for secure token signing. See the [CLI Reference](doc/cmd.md) for all options.

---

## Install

| Method | Details |
|---|---|
| **Pre-built binary** | Download from [GitHub Releases](https://github.com/allankoechke/mantisbase/releases), extract, and run `./mantisbase serve` → [Installation Guide](doc/installation.md) |
| **Docker** | `docker run -p 7070:8080 allankoech/mantisbase` → [Docker Guide](doc/docker.md) |
| **Build from source** | `git clone --recurse-submodules https://github.com/allankoechke/mantisbase.git && cd mantisbase && cmake -B build && cmake --build build` then run `./build/bin/mantisbase serve` → [Installation Guide](doc/installation.md) |
| **Embed in C++** | Add as a CMake submodule and `#include <mantisbase/mantisbase.h>` in your app → [Embedding Guide](doc/embedding.md) |
| **Python package** | `pip install mantisbase` (CPython 3.10–3.14 wheels; Windows ARM64 from 3.11) → [Python Bindings](doc/python.md) |
| **C++ dev package** | Prebuilt shared library + headers, no source build (`*-linux-cpp-dev.zip`, `*-windows-cpp-dev.zip`, `*-darwin-cpp-dev.zip`) → [C++ Dev Package Guide](doc/cpp-dev-package.md) |
| **HTTP SDKs** | JS / Python / Go / C++ clients for `/api/v1/` → [HTTP SDKs](doc/sdk.md) |

> **Requirements**: C++20 compiler (GCC/MinGW 13+, Apple Clang 15+). Linux builds need `libpq-dev` and `uuid-dev`, macOS builds need `brew install libpq ossp-uuid` for PostgreSQL support. No external runtime dependencies — everything is bundled.

---

## Documentation

| Doc | Description |
|---|---|
| [Examples](examples/README.md) | Copy-paste schemas, migrations, and HTTP scripts |
| [Quick Start](doc/QuickStart.md) | Get running in under 2 minutes |
| [Installation](doc/installation.md) | Binary, source, and embedding setup |
| [C++ Dev Package](doc/cpp-dev-package.md) | Prebuilt shared library + headers for your own app |
| [CLI Reference](doc/cmd.md) | Command-line options, migrations, backups, and update |
| [API Reference](doc/api.md) | REST index: entity CRUD, auth notes, and custom routes |
| [Schemas](doc/schemas.md) | Schema CRUD, field types, views, indexes, and foreign keys |
| [Query and batch](doc/query.md) | List filters, sort, fields, expand, and batch writes |
| [Realtime](doc/realtime.md) | SSE, WebSocket, and user channels |
| [System API](doc/sys.md) | Health, metrics, backups, logs, settings, SMTP, and update |
| [Authentication](doc/auth.md) | MbAuth endpoints and JWT flow |
| [Access Rules](doc/rules.md) | Permission system and expressions |
| [Docker](doc/docker.md) | Container deployment |
| [File Handling](doc/files.md) | Upload, serve, catalog, and protected files |
| [Health Check](doc/healthcheck.md) | Readiness endpoint |
| [Scripting](doc/scripting.md) | First-class JavaScript routes, requests, workers, and migrations |
| [Python](doc/python.md) | Secondary embedding (`pip install mantisbase`); can also load the JS scripts |
| [HTTP SDKs](doc/sdk.md) | JavaScript, Python, Go, and C++ clients for the REST API |
| [Embedding](doc/embedding.md) | Use MantisBase as a C++ library |

Full API docs: [docs.mantisbase.com](https://docs.mantisbase.com/latest/)

---

## Community

Questions, ideas, or feedback? Join the conversation on [Discord](https://discord.gg/9437XTKRvN) or [GitHub Discussions](https://github.com/allankoechke/mantisbase/discussions).

Watch the [YouTube playlist](https://youtube.com/playlist?list=PLsG0sKNmNpyQwsZuReuqo_nl_j4SdJoiJ&si=a9jFK4QjFJb06NAw) for tutorials and walkthroughs.

## Contributing

Contributions are welcome! See [CONTRIBUTING.md](CONTRIBUTING.md) for guidelines on how to get involved.

For AI-assisted app building on MantisBase, see [AGENTS.md](AGENTS.md) and [examples/](examples/README.md).

## License

[MIT](LICENSE) © 2025 Allan K. Koech
