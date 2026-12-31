# MantisBase documentation site

This folder builds [docs.mantisbase.com](https://docs.mantisbase.com/latest/).

## Preview

You need Node.js 22, Doxygen, Go, and Python 3.

```bash
cd website
npm install
npm run dev
```

The preview serves the guides in this checkout at `http://127.0.0.1:4321/`. By default it fetches the SDK repositories from GitHub. To use local SDK checkouts, set `MB_DOCS_SDK_DIR` to the folder that contains them. A checkout named `mantisbase-sdk-js-docs-site` is preferred over `mantisbase-sdk-js`.

```bash
MB_DOCS_SDK_DIR=.. npm run dev
```

## Build

```bash
npm test
npm run build
npm run check
npm run preview
```

`npm run build` builds the current checkout. `npm run build:all` builds the latest stable release, the two releases before it, and a newer pre-release when one exists. The latest stable release is served at `/latest/`.

Pass `--no-cpp` or `--no-sdk` to skip those sections. `MB_DOCS_OLDER_VERSIONS` changes how many older stable releases are published. The default is 2.

## Write a guide

Guides live in `doc/`. Each page starts with front matter:

```md
---
title: Page title
description: One sentence for search results and link previews.
group: start
order: 10
label: Short sidebar name
---
```

`group` is one of `start`, `concepts`, `rest`, `auth`, `realtime`, `files`, `scripting`, `sdk`, `ops`, `embed`, or `other`. Link to another guide with a normal Markdown link, such as `[Authentication](auth.md)`. Link to a C++ symbol with `[MbRouter](cpp:mb::MbRouter)`.

Code examples that should offer curl and the SDKs use tab markers:

```md
<!-- tabs -->
**curl**
```bash
curl http://localhost:7070/api/v1/health
```
**JavaScript**
```js
await mb.send("GET", "/health");
```
<!-- /tabs -->
```

Keep `@auth`, `@req`, and `@record` in access-rule text. They are part of the rule language.

## SDK docs

Each SDK section has a getting-started guide and an API reference. The guide comes from `guide/getting-started.md` in the SDK repository. If that file is missing, the build uses `README.md`.

The build picks an SDK revision in this order:

1. The same tag as the MantisBase release.
2. The newest earlier SDK tag in the same minor line.
3. The SDK `master` branch, for the newest published MantisBase version.
4. The SDK `master` branch on the latest stable release, only while that SDK has no tag for this release or an earlier one. The page says which MantisBase version the SDK targets.

If an SDK cannot be built, the site reuses the last good copy or links to the SDK repository.

## Publish

`.github/workflows/docs.yml` publishes the site to `docs/` on the `gh-pages` branch. It runs when a `v*` tag is pushed, when an SDK repository sends an `sdk-updated` event, when you start it by hand, and once a day.

GitHub accepts the SDK event and a manual run only after this workflow is on `master`. Until a new tag includes the rewritten guides, the site shows the converted guides from the existing tags.

To have an SDK rebuild the docs as soon as it changes, add a `DOCS_DISPATCH_TOKEN` secret to that SDK repository. The token needs permission to send a repository dispatch to `allankoechke/mantisbase`. Without the secret, the daily check still picks up the change.

`.github/workflows/docs-check.yml` builds the docs on a pull request and fails when an internal link or anchor is broken.
