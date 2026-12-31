# GitHub Actions workflows

## Workflows

- **ci.yml** — Build and test on push/PR to `master`, `v0.4.x`, `v0.5.x`, and `0.5.x`. Uses `build-matrix.yml`. A separate `postgres` job runs the same test suite against a PostgreSQL 18 service container.
- **bench-nightly.yml** — Nightly (and manual) hub-sizing run: Release build, `bench/scripts/run_hub_bench.sh --quick` by default. Not a pull-request gate. Manual dispatch can request the full 60s/180s/3-repeat windows.
- **release.yml** — On tag push `v*`: build, create GitHub Release with assets, then build and push Docker image. Uses `build-matrix.yml` and `docker-publish.yml`. The release notes are the grouped changelog from `.github/release/changelog.sh` (stable tags: changes since the previous stable release; pre-release tags: changes since the previous pre-release), and the same text is attached as `CHANGELOG.md`. Stable tags (e.g. `v1.2.0`) create a normal GitHub Release and push Docker tags `{version}` and `latest`. Pre-release tags (e.g. `v1.2.0-beta.1`, `v1.2.0-alpha.1`, `v1.2.0-rc.1`) create a GitHub pre-release and push Docker tags `{version}` plus a moving channel tag (`alpha`, `beta`, or `rc`); they do not update `latest`. Once the GitHub Release exists, the `discord` job posts its changelog to Discord (see [Discord release notifications](#discord-release-notifications)).
- **docs.yml** — Build the versioned docs site and publish it to `docs/` on `gh-pages`. It runs on every `v*` tag, when an SDK repository asks for a rebuild, on a manual run, and once a day. The build scripts come from the default branch, and the guides come from the release tags. A daily run publishes only when an SDK branch or tag has changed. See [website/README.md](../../website/README.md).
- **docs-check.yml** — On a pull request that touches the docs, build the current guides and fail if an internal link or anchor is broken.
- **build-matrix.yml** — Reusable: matrix build (Linux x86-64 on `ubuntu-latest`, Linux aarch64 on `ubuntu-24.04-arm`, Windows x86-64, Windows ARM64 on `windows-11-arm` via llvm-mingw, macOS Apple Silicon on `macos-latest`), test, and on tag zip/upload artifacts. Job names show the platform (e.g. `Build (linux-aarch64)`). Library and per-platform header artifacts (`mantisbase_<tag>_<platform>-lib/-headers`) feed both the dev-package and the Python wheels. Platform binary zips include `README.md` and `LICENSE`. macOS prebuilts are Apple Silicon only (Intel Macs build from source).

## Build caching

`build-matrix.yml` speeds up rebuilds with a compiler cache via [`hendrikmuhs/ccache-action`](https://github.com/hendrikmuhs/ccache-action):

- **Linux / macOS:** `ccache` as `CMAKE_C_COMPILER_LAUNCHER` / `CMAKE_CXX_COMPILER_LAUNCHER`
- **Windows:** `sccache` (more reliable with MinGW / llvm-mingw than ccache)
- **Keys:** per `platform` + compiler + build type (suffix `-v1`). The scripting job uses its own key (`…-scripting-v1`)
- **Windows ARM:** the llvm-mingw toolchain tree at `C:\llvm-mingw` is cached by upstream release tag

To bust a poisoned or stale compiler cache, bump the key suffix in `build-matrix.yml` (e.g. `-v1` → `-v2`) and re-run CI. A cold miss falls back to a full compile automatically.
- **docker-publish.yml** — Reusable: build a multi-arch image (`linux/amd64`, `linux/arm64`) from `docker/`, push to Docker Hub. Stable releases get `{version}` and `latest`; pre-releases get `{version}` and the channel tag (`alpha`, `beta`, or `rc`).
- **sdk-notify.yml** — On tag push `v*` (or manual dispatch): if `doc/openapi.yaml` changed versus the previous `v*` tag (the first tag counts as changed), notify the public SDK repositories. Independent of `release.yml`. Requires `SDK_DISPATCH_TOKEN` to dispatch.
- **bindings-python.yml** — On tag push `v*` or manual dispatch: first runs the main build (`engine` job via `build-matrix.yml`), then builds Python wheels per platform (Linux x86-64/aarch64, Windows x86-64/ARM64, macOS Apple Silicon) × CPython 3.10–3.14 (Windows ARM64 starts at 3.11; 3.9 is not published). Each wheel job `cmake --install`s nothing itself — it downloads the engine `-lib`/`-headers` artifacts, assembles a standard prefix, runs `pip wheel` against it, repairs the wheel (`auditwheel`/`delocate`/`delvewheel`, which vendors the engine library and stamps the platform tag), installs it, and runs `bindings/python/tests` (schema CRUD, SQL, auth, files, mail, and HTTP routes, not only `import mantisbase`). It then uploads the wheel. Then publishes wheels + sdist to PyPI via trusted publishing. Wheel jobs only run on tags (engine artifacts exist only there). The package version is the CMake `project(MantisBase VERSION ...)` value. Pre-release tags are published as PEP 440 versions: `v1.2.0-alpha.1` → `1.2.0a1`, `v1.2.0-beta.1` → `1.2.0b1`, `v1.2.0-rc.1` → `1.2.0rc1`. A tag whose numeric version differs from CMake fails the job.

## Discord release notifications

The `discord` job in `release.yml` runs after the GitHub Release is created, for stable and pre-release tags. `.github/release/discord-notify.sh` posts the release body with a link to the release page. The title and color show whether the tag is stable, alpha, beta, or a release candidate. A changelog that does not fit in one Discord embed is shortened at a line boundary.

To enable it, create a webhook in the Discord channel (**Edit Channel → Integrations → Webhooks**) and save its URL as the repository secret `DISCORD_RELEASE_WEBHOOK`. Without the secret the job skips the post. A Discord error does not fail the release or hold up the Docker image; re-run the `discord` job to post again.

## Release tag convention

Use SemVer-style tags:

- Stable: `v1.2.0` → Docker `1.2.0`, `latest`; Python `1.2.0`
- Beta: `v1.2.0-beta.1` → Docker `1.2.0-beta.1`, `beta`; Python `1.2.0b1`
- Alpha: `v1.2.0-alpha.1` → Docker `1.2.0-alpha.1`, `alpha`; Python `1.2.0a1`
- RC: `v1.2.0-rc.1` → Docker `1.2.0-rc.1`, `rc`; Python `1.2.0rc1`