---
title: Extending with JavaScript
description: Add custom logic to a running MantisBase server with JavaScript.
group: scripting
order: 240
label: Overview
---

JavaScript is the first-class way to extend a MantisBase server and to write migrations. On startup the binary loads scripts from the configured scripts directory. The entry file is **`main.mb.js`**. Schema history lives in `migrations/*.js`; see the [CLI Reference](cmd.md).

Python embedding is secondary. A Python process can drive the same engine on its own, and it can also point `scripts_dir` at these JavaScript files. See the [Python Bindings](python.md) guide. Apps call custom script routes over HTTP with the [HTTP SDKs](sdk.md) (`send()`).

Scripts run once at startup. Custom routes registered via `app.router().addRoute()` are stored in the Duktape heap and invoked by the C++ HTTP layer when matching requests arrive.

The scripts directory is resolved as follows:
- By default: a `scripts` folder next to the `mantisbase` binary
- Override with `--scriptsDir /some/path` (see [Command-line options](cmd.md))

## In this section

- [Routes and middleware](scripting/routes.md): Add HTTP routes and middleware in JavaScript.
- [Data and services](scripting/data.md): Use entities, the database, and server services from JavaScript.
- [Lifecycle hooks](scripting/hooks.md): Run JavaScript when the server starts or records change.
- [Workers and HTTP client](scripting/workers.md): Run background workers and call other services from JavaScript.
- [Migrations](scripting/migrations.md): Keep schema changes in versioned JavaScript files.

## Modules

`require(id)` loads a CommonJS module and returns `module.exports`. Call it from `main.mb.js` or from another module. A missing module throws `Cannot find module '<id>'`. A non-string argument throws a type error.

Resolution stays inside the scripts directory. A path that leaves that directory, including through `..` or a symlink, is treated as missing and is not executed.

- `require("messaging")` looks for `messaging`, `messaging.js`, or `messaging/index.js` in the scripts directory, then in `node_modules` folders from the current file up to the scripts directory, including `scripts/node_modules`.
- `require("./helper")` and `require("../helper")` resolve from the file that called `require`. From `main.mb.js`, that directory is the scripts directory.
- An absolute path is accepted only when it stays inside the scripts directory.
- A package directory may set `"main"` in `package.json`. Otherwise `index.js` is used.
- Only JavaScript files are loaded. `.json` files are not modules.
- The first successful `require` of a file runs it once. Later calls return the cached `module.exports`. A circular `require` returns the exports object as it stands at that moment.
- If the module throws while loading, it is removed from the cache and the error is thrown to the caller.

Inside a required module, CommonJS locals are available:

| Name | Meaning |
|---|---|
| `module` | `{ id, filename, loaded, exports }` |
| `exports` | The initial `module.exports` object |
| `require` | The same loader, with relative paths resolved from this file |
| `__filename` | Absolute path of this module |
| `__dirname` | Directory of this module |

Assign `module.exports` to export one value. Add properties to `exports` to export several names. Replacing `module.exports` after other code has kept a reference to `exports` does not update that earlier reference.

`main.mb.js` itself is a global script, not a module. `module`, `exports`, `__filename`, and `__dirname` are defined only inside files loaded by `require`.

`app.loadScript(path)` runs another file as a global script. It does not return `module.exports` and it does not use the module cache.

```js
const ms = require("messaging");
ms.call_func();
const item = new ms.ClassDef();
```

```js
// scripts/messaging.js
const helper = require("./messaging-helper");

function call_func() {
    return helper.prefix() + "called";
}

function ClassDef() {
    this.ok = true;
}

module.exports = { call_func: call_func, ClassDef: ClassDef };
```

```js
// scripts/node_modules/greeter/index.js
exports.hello = function () {
    return "hi";
};
```

## Type hinting

Copy `mantisbase.d.ts` (repo root) next to your scripts for autocompletion and inline docs in VS Code, Cursor, and other editors with JavaScript type checking:

```bash
cp mantisbase.d.ts ./scripts/
```

It covers the whole JS surface: `app` (router, db, settings, auth, API keys, OAuth, mailer, files, logs, realtime), `requests`, `require`, `workers`, `middlewares`, `utils`, `console`, request/response objects, and the `onServerStart` / `onRecordCreated` / `onRecordUpdated` lifecycle hooks.

## Build and runtime switches

| Switch | Effect |
|---|---|
| `MB_SCRIPTING_ENABLED=ON` (CMake) | Compile Duktape bindings into the binary |
| `--disable-scripting` / `--no-scripting` | Skip VM init and script load at runtime |
| `MB_SCRIPTING_DISABLED=1` | Same as `--disable-scripting` |

For a deployment that only needs the built-in API, such as a shared hub instance, run the standard image with `MB_SCRIPTING_DISABLED=1`, or build with `-DMB_SCRIPTING_ENABLED=OFF` to leave Duktape out of the binary. JavaScript migrations need scripting, so keep the migrations directory empty in that setup.

## Thread safety

Main-script JavaScript uses a **single Duktape heap** guarded by a mutex. One thread runs JavaScript at a time. Each route handler, middleware, and record hook runs on its own Duktape thread on that heap, and JavaScript routes run off the server event loop.

While a route handler, middleware, or record hook waits in one of these calls, it releases the lock so other JavaScript can run:

- `app.db().query(...)`
- The record methods of `app.entity(name)`: `create`, `list`, `listPage`, `read`, `update`, `remove`, `count`, `createMany`, `updateMany`, and `removeMany`
- `requests` calls, including opening a WebSocket or event source, `receive`, and `next`
- `worker.join()`
- `utils.hashPassword` and `utils.verifyPassword`

A script route can therefore call another script route on the same server with `requests`.

Global state can change across any of these calls. Code between two such calls still runs without interruption. Do not rely on a check made before a call still being true after it; use a database constraint or a transaction when two steps must happen together.

The lock stays held in these cases:

- Top-level code in `main.mb.js`, `onServerStart()`, `onServerShutdown()`, and migrations
- Code run by `app.loadScript()` and the top level of a module loaded with `require`
- The rest of a handler after it calls `app.db().session()` or `app.db().queryOn(...)`, so a leased session and its transaction are not shared with other handlers
- Other bindings, such as `app.auth()`, `app.mailer()`, and the C++ `middlewares`

Long-running JavaScript loops still block every other script. Keep handlers fast, or move that work to a worker.

`workers.run(path)` starts a script on its own thread and its own Duktape heap. That worker does not share JavaScript objects with the main script, and it does not take the main script lock. Incoming WebSocket frames and SSE events are queued by the network thread. They reach JavaScript only when the script calls `receive` or `next`.
