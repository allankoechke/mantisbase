# Contributing to MantisBase

Thank you for contributing to MantisBase — a self-hosted C++20 Backend-as-a-Service with auto-generated REST APIs, authentication, realtime SSE, file uploads, and an admin dashboard.

## Development setup

### Prerequisites

- C++20 compiler (GCC or MinGW 13+)
- CMake 3.22 or higher
- Git with submodule support
- Linux only: `libpq-dev` and `uuid-dev` (PostgreSQL support)

### Build

```bash
git clone --recurse-submodules https://github.com/allankoechke/mantisbase.git
cd mantisbase
cmake -B build
cmake --build build
./build/bin/mantisbase serve
```

Optional: install [`ccache`](https://ccache.dev/) (or `sccache` on Windows) and pass the launcher at configure time for faster incremental rebuilds of `3rdParty/` and the engine:

```bash
cmake -B build -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
```

CI uses the same launcher pattern (see `.github/workflows/README.md`).

### Tests

Tests are disabled by default. Enable them at configure time:

```bash
cmake -B build -DMB_BUILD_TESTS=ON
cmake --build build
cd build && ctest --output-on-failure
```

CI runs the same test suite on Linux for every pull request.

The suite uses SQLite by default. To run it against PostgreSQL (Linux and macOS), point `MB_TEST_POSTGRES_URL` at an empty database. The tests write to it and leave tables behind, so recreate the database before each run. CI does this in the `postgres` job of `.github/workflows/ci.yml`.

```bash
docker run -d --rm --name mb-test-pg -p 55432:5432 \
  -e POSTGRES_USER=mantis -e POSTGRES_PASSWORD=mantis -e POSTGRES_DB=mantis_test postgres:18
cd build && MB_TEST_POSTGRES_URL="host=127.0.0.1 port=55432 dbname=mantis_test user=mantis password=mantis" \
  ctest --output-on-failure
```

Python bindings, after a wheel is installed in the active environment:

```bash
python -m unittest discover -s bindings/python/tests -v
```

Scripting is on by default. The scripting tests:

```bash
cmake -B build -DMB_BUILD_TESTS=ON
cmake --build build
cd build && ctest --output-on-failure -R Scripting
```

Place test routes in `tests/scripting/main.mb.js` (loaded automatically via `scriptsDir` in the test fixture).

### Useful CMake options

| Option | Default | Description |
|---|---|---|
| `MB_BUILD_TESTS` | OFF | Build and register unit/integration tests |
| `MB_SHARED_DEPS` | OFF | Build dependencies as shared libraries |
| `MB_BUILD_SHARED_LIB` | OFF | Also produce a shared `libmantisbase` alongside the static library |
| `MB_SCRIPTING_ENABLED` | ON | Enable JavaScript extensions via Duktape |
| `MB_BUILD_BINDINGS` | OFF | Build the Python bindings (`bindings/python`); requires a shared library |
| `MB_BUILD_DOCS` | ON | Generate the C++ API docs with Doxygen. The published site is built from `website/` |

To preview the docs site, run `npm install` and `npm run dev` in `website/`. See [website/README.md](website/README.md).
| `MB_BUILD_WITH_ASAN` | ON | AddressSanitizer on Linux debug builds |

## Project layout

```
mantisbase/
├── include/mantisbase/   # Public headers
├── src/                  # Core implementation
├── tests/                # Unit and integration tests
├── doc/                  # User and API documentation
├── examples/             # Copy-paste schemas, migrations, HTTP scripts
├── bindings/             # Python package (bindings/python)
├── .cursor/skills/       # Cursor skills for vibecoding on MantisBase
├── cmake/                # Dependency and build modules
├── 3rdParty/             # Git submodules (Drogon, SOCI, etc.)
├── admin/                # Svelte admin dashboard source (Vite)
├── libs/                 # Additional bundled libraries
└── docker/               # Container deployment
```

### Admin dashboard

C++ builds stay Node-free: `3rdParty/mb-admin/public` already contains the production SPA. To change the UI:

```bash
cd admin
npm install
npm run dev          # http://127.0.0.1:5173/mb/ with API proxy to :7070
npm run build        # write admin/dist
```

Copy `admin/dist/` into `3rdParty/mb-admin/public/` before committing UI changes so `cmake --build` still embeds the dashboard without npm.


Key dependencies are managed as git submodules under `3rdParty/` and wired in through `cmake/`.

## Guidelines

### Code style

- Use C++20 and match existing patterns in the surrounding code.
- Keep changes focused; avoid unrelated refactors in the same pull request.

### Compiler warnings

First-party sources under `src/`, `include/mantisbase/`, `tests/`, and `bindings/` should build without warnings on the compilers CI uses (Linux GCC, Windows MinGW, and macOS Clang/AppleClang).

Treat discarded `[[nodiscard]]` results as real issues: use the value, or mark a deliberate discard with `(void)` / `std::ignore`. Prefer fixing the code over disabling warnings on MantisBase targets.

Keep vendored noise out of first-party translation units with `SYSTEM` include directories and target-scoped warning flags on dependencies we compile ourselves. Do not pass blanket `-w` to MantisBase targets. Do not edit files under `3rdParty/` unless an upstream patch is required.

### Commit messages

Use clear, descriptive messages. Conventional prefixes are welcome:

```
feat: add API key rotation endpoint
fix: resolve SSE reconnect race on PostgreSQL
docs: update auth guide for OAuth providers
test: cover expired JWT refresh flow
```

### Pull requests

1. Fork the repository and create a branch from `master`.
2. Make your changes and add tests when behavior changes.
3. Ensure the project builds and tests pass (`-DMB_BUILD_TESTS=ON`).
4. Open a pull request with a short summary and links to related issues.

When changing the HTTP API, update `doc/openapi.yaml` (keep a stable `operationId` on every operation) and the relevant guides under `doc/`. Note SDK impact in the change description so [HTTP client SDKs](doc/sdk.md) can follow. Update matching files under `examples/` when schema or endpoint patterns change.

## Reporting issues

Search [existing issues](https://github.com/allankoechke/mantisbase/issues) first. Include:

- OS, compiler, and MantisBase version
- Steps to reproduce
- Expected vs actual behavior
- Relevant logs (omit secrets and tokens)

## Getting help

- [Discord](https://discord.gg/9437XTKRvN) — chat and community discussion
- [GitHub Discussions](https://github.com/allankoechke/mantisbase/discussions) — questions and ideas
- [GitHub Issues](https://github.com/allankoechke/mantisbase/issues) — bugs and feature requests
- [Documentation](https://docs.mantisbase.com/latest/) — guides and API reference

## License

By contributing, you agree that your contributions are licensed under the [MIT License](LICENSE).
