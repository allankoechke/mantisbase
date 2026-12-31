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

### Modules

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

### Type hinting

Copy `mantisbase.d.ts` (repo root) next to your scripts for autocompletion and inline docs in VS Code, Cursor, and other editors with JavaScript type checking:

```bash
cp mantisbase.d.ts ./scripts/
```

It covers the whole JS surface: `app` (router, db, settings, auth, API keys, OAuth, mailer, files, logs, realtime), `requests`, `require`, `workers`, `middlewares`, `utils`, `console`, request/response objects, and the `onServerStart` / `onRecordCreated` / `onRecordUpdated` lifecycle hooks.

### Build and runtime switches

| Switch | Effect |
|---|---|
| `MB_SCRIPTING_ENABLED=ON` (CMake) | Compile Duktape bindings into the binary |
| `--disable-scripting` / `--no-scripting` | Skip VM init and script load at runtime |
| `MB_SCRIPTING_DISABLED=1` | Same as `--disable-scripting` |

For a deployment that only needs the built-in API, such as a shared hub instance, run the standard image with `MB_SCRIPTING_DISABLED=1`, or build with `-DMB_SCRIPTING_ENABLED=OFF` to leave Duktape out of the binary. JavaScript migrations need scripting, so keep the migrations directory empty in that setup.

### Thread safety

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

## Application
Mantis exposes a global object `app` that provides access to the following properties. Despite them being both `READ` and `WRITE`, note that some of these properties are evaluated only once when initializing, as such, update to the values will not have any impact.
- `app.host`:Get HTTP server host, by default `0.0.0.0`.
- `app.port`: Get HTTP server port, by default `7070`.
- `app.poolSize`: Get the database connection pool size, 2 for SQLite, 10 for PostgreSQL.
- `app.publicDir`: Get/Set the public directory for serving static files (html, css, js, etc.)
- `app.dataDir`: Get/Set the directory for storing database files in _SQLite_ backend and file assets linked in database records.
- `app.devMode`: Get/Set the developer mode to log trace information on the console.
- `app.dbType`: Get the database type used, by default it's _SQLite_.
- `app.secretKey`: Get/Set secret key used in signing JWT tokens.
- `app.version`: Get Mantis version.

Additionally, some methods are exposed on the `app` object:
- `app.close()`: Close the application gracefully.
- `app.quit(exitCode, reason)`: Close the application gracefully with a _exitCode_ and a _reason_.
- `app.db()`: Get the database unit instance.
- `app.router()`: Get the router unit instance.
- `app.settings()`: Key/value app configuration (`get`, `set`, `configs`, `reload`). `set` persists and applies immediately. `get("smtp")` and `configs()` return `smtp.password` as `"********"` when a password is stored. `reload` re-reads the database and reapplies SMTP (and CORS) from that record.
- `app.auth()`: JWT sessions, email sign-in codes, email verification, password reset, plus `apiKey()` and `oauth()`.
- `app.mailer()`: Outbound SMTP (`configure`, `send`, `sendTest`, templates, mock `sentMessages`).
- `app.files()`: Entity upload directories (`createDir`, `dirPath`, `filePath`, `removeFile`, `fileExists`) and custom `@scripts` helpers (`saveCustom`, `listCustom`, `getCustom`, `removeCustom`).
- `app.logs()`: Structured logging (`info`, `warn`, `error`, `critical`, `debug`, `trace`). `error` and `critical` both record a critical log. `info`, `warn`, and `critical` are queued into the log database. `debug` and `trace` stay on the console unless `databaseDebugLogs` is true.
- `app.rt()`: Realtime change notifications (`notifyChange`, `addDbHooks`, `dropDbHooks`) and in-memory channels (`createChannel`, `publishChannel`, `deleteChannel`).
- `app.entity(name)`: In-process CRUD for one table. `app.hasEntity(name)` reports whether the schema is loaded.
- `app.schemas`: Migration-only helpers (`create`, `update`, `drop`) for entity tables. Available while a `*.js` migration runs.
- `app.loadScript(path)`: Load an additional script relative to `scriptsDir`.

### Entity CRUD

`app.entity("posts")` returns a handle with `create`, `list`, `listPage`, `read`, `update`, `remove`, `count`, `createMany`, `updateMany`, and `removeMany`. These calls skip HTTP access rules, same as Python. Related foreign keys expand when `opts.expand` is set. Password, hidden, and secret fields stay redacted.

```js
const posts = app.entity("posts");
const created = posts.create({ title: "Hello" });
const page = posts.listPage({
    pagination: { limit: 20 },
    sort: "title",
    fields: "id,title,author",
    expand: "author"
});
posts.update(created.id, { title: "Updated" });
posts.remove(created.id);
```

`read` returns `null` when the record is missing. Batch helpers accept at most 100 records and reject file fields.

### Settings

`app.settings()` reads and writes the same configuration record as the admin dashboard (**Settings** at `/mb/settings`) and `PATCH /api/v1/sys/settings/config`. SMTP changes take effect on the mailer immediately. See [SMTP](sys.md#smtp) for field names, TLS modes, and the password mask.

```js
app.settings().set("smtp", JSON.stringify({
    host: "smtp.example.com",
    port: 587,
    user: "mailer",
    password: "s3cret",
    from: "app@example.com",
    tls: true
}));

const smtp = JSON.parse(app.settings().get("smtp"));
// smtp.password is "********" when a password is stored.
// Pass that mask, or omit password, to keep the stored secret.
// Pass "" to clear it.
```

`MB_DISABLE_CONFIG_MUTATIONS` blocks dashboard and PATCH writes. `app.settings().set` still persists, because the script runs inside the server.

### Mailer

`app.mailer()` sends mail through the same SMTP settings as the dashboard. `config()` returns an object and masks a stored password as `"********"`. Passing that mask back to `configure` keeps the stored password. `send` delivers one message. Mock hosts (`mock`, `localhost:0`) capture it in `sentMessages()` instead of opening a connection.

```js
app.mailer().configure({
    host: "smtp.example.com",
    port: 587,
    user: "mailer",
    password: "s3cret",
    from: "app@example.com",
    tls: true
});

app.mailer().send("user@example.com", "Hello", "<p>Hello</p>", "Hello");
app.mailer().sendTest("user@example.com");
```

`checkRateLimit(email, maxPerHour)` is required with both arguments. `loadTemplate(name, variables)` takes an object of strings, or `null` when there are no variables. `applySettings(configs)` reads the `smtp` object from a settings document. `settings().get` and `settings().set` still use JSON strings.

### Auth, API keys, and OAuth

`createToken`, `verifyToken`, and `refreshSession` still take and return JSON strings. The mail, sign-in, API key, and OAuth methods take and return objects.

```js
const auth = app.auth();
const token = auth.createToken(JSON.stringify({ id: "user123", entity: "users" }), 3600);
JSON.parse(auth.verifyToken(token));

auth.requestLoginOtp("users", "user@example.com");
const session = auth.loginWithOtp("users", "user@example.com", "123456");
auth.notifyEmailVerification("users", userId);
auth.requestEmailVerification("users", "user@example.com", req.getHeader("Host", ""));
auth.confirmEmailVerification("users", token);
auth.requestPasswordReset("users", "user@example.com", req.getHeader("Host", ""));
auth.confirmPasswordReset("users", token, "new-password");
auth.rejectUnverifiedLogin("users", user);
```

`requestLoginOtp`, `requestEmailVerification`, and `requestPasswordReset` return `{ sent: true }` even when the address is unknown, and they send nothing in that case. They throw when SMTP is not configured.

`auth.apiKey()` creates and lists keys. `permissions` is an array of capability strings, or `null` for the owner's full access. Unknown permissions are rejected. `expiresAt` is empty when the key does not expire. `create` returns an object that includes the raw `key` once.

```js
const created = auth.apiKey().create("users", userId, "CI token", [], "");
auth.apiKey().revoke(created.id, "users", userId);
auth.apiKey().list("users", userId);
auth.apiKey().listAdmin();
auth.apiKey().createAdmin(adminId, "Admin token", null, "");
```

`auth.oauth()` configures providers and builds login URLs. The OAuth encryption key is not exposed.

```js
const oauth = auth.oauth();
oauth.addProvider({
    name: "google",
    client_id: "...",
    client_secret: "..."
});
oauth.listProviders();
oauth.enableProvider("users", providerId);
oauth.authorizeUrl("users", "google", redirectUri);
oauth.handleCallback("users", "google", code, state);
oauth.providers("users");
oauth.disableProvider("users", providerId);
```

## MbDatabase
The `DatabaseUnit` object returned from the `app.db()` method exposes the following methods and properties:
```js
const db = app.db() // Get db unit instance
```
- `db.connected`: Property to read the connection state to the database.
- `db.session()`: Request a database session object which is used for executing SQL queries and other database operations. Returns an instance of `soci::session` object.
- `db.query(sql_query, [bind objects])`: Execute SQL on a newly leased session. The first argument is the SQL, followed by optional bind objects. During a JS migration, `query` uses the migration transaction session.
- `db.queryOn(session, sql_query, [bind objects])`: Execute SQL on a session you already leased. Use this inside `begin` / `commit` / `rollback`. Outside a migration, `db.query` cannot see that transaction, because it leases a different connection.

```js
const db = app.db();
const items = db.query("SELECT * FROM mb_store");
console.log("Settings: ", JSON.stringify(items));

// Find a specific data or value based on some column
// The bind value name in SQL (`:id` here) should match the bind's object key `id`
const r = db.query("SELECT * FROM mb_store WHERE id = :id", { id: "12509202836555480207" });
console.log("Settings:  ", r.id); // `r` may be null if not found.
```

### Session
The session method returns an instance that exposes the following methods and properties:
```js
const sess = db.session() // Lease a session for executing db actions
```
- `sess.close()`: Close a specific database session. Note that, if the poolSize is greater than 1, this only closes the _sess_ we borrowed earlier.
- `sess.reconnect()`: Reconnect the session instance.
- `sess.connected`: Property to get session instance connection status.
- `sess.begin()`
- `sess.commit()`
- `sess.rollback()`

```js
const sess = db.session();
db.queryOn(sess, "CREATE TABLE IF NOT EXISTS notes (id TEXT PRIMARY KEY, body TEXT)");
sess.begin();
db.queryOn(sess, "INSERT INTO notes (id, body) VALUES (:id, :body)", { id: "1", body: "kept" });
sess.commit();

sess.begin();
db.queryOn(sess, "INSERT INTO notes (id, body) VALUES (:id, :body)", { id: "2", body: "dropped" });
sess.rollback();
```
- `sess.getQuery`
- `sess.getLastQuery`
- `sess.getLastQueryContext`
- `sess.gotData`
- `sess.getLastInsertId`
- `sess.getBackendName`
- `sess.emptyBlob`

## MbRouter
The router instance allows binding handlers and optional middlewares to given routes from JavaScript.
- `app.router().addRoute(method, path, handler, [middlewares])`: Create a route for a given HTTP method, on a given *path* with the given handler function with optional middleware functions.
- `app.router().get(path, handler, [middlewares])`: Shorthand for `addRoute("GET", ...)`.
- `app.router().post(path, handler, [middlewares])`: Shorthand for `addRoute("POST", ...)`.
- `app.router().put(path, handler, [middlewares])`: Shorthand for `addRoute("PUT", ...)`.
- `app.router().patch(path, handler, [middlewares])`: Shorthand for `addRoute("PATCH", ...)`.
- `app.router().delete(path, handler, [middlewares])`: Shorthand for `addRoute("DELETE", ...)`. (`delete` is a reserved word, so some editors/linters prefer the `app.router()["delete"](...)` spelling — both work.)
- `app.router().redirect(from, to[, status[, methods]])`: Redirect requests from one path to another without a handler. `status` is a 3xx code (default `302`); `methods` is a single method name or an array of method names allowed for the redirect (default `["GET"]`, pass `[]` to allow all methods).
- `app.router().broadcastChange(eventJson)`: Push a change event, as a JSON string, to realtime subscribers.

```js
app.router().addRoute("GET", "/test", function (req, res){
    // ...
}) 

// Shorthand equivalents
app.router().get("/test", function (req, res){
    // ...
})

app.router().put("/test/:id", function (req, res){
    // ...
})

// With one or more middlewares
app.router().get("/test", function (req, res){
    // ...
}, function (req, res){
    // ...
    return true
}) 

// Redirect an old path to a new one (302 Found, GET-only by default)
app.router().redirect("/old/path", "/test")

// Permanent redirect allowing several methods
app.router().redirect("/old/upload", "/test", 301, ["GET", "POST"])
```

## Requests
To add a new request endpoint in JS, Mantis exposes a `addRoute` method having the following signature:

```js
app.router().addRoute(method, path, function_handler) 
// With Middlewares
app.router().addRoute(method, path, function_handler, middleware1, middleware2, ...)
// Shorthands: app.router().get/post/put/patch/delete(path, function_handler, ...middlewares)
```
Let's add a `/test` route.
```js
app.router().addRoute("GET", "/test", function (req, res){
    // Request Handler Method
    res.json(200, { a: 5, b: 4 })
}) 

// With one or more middlewares
app.router().addRoute("GET", "/test", function (req, res){
    // Request Handler Method
    res.json(200, { a: 5, b: 4 })
}, function (req, res){
    // Handler Body
    
    // If the middleware is successful, return true
    // if we encounter an error, return false to abort route execution
    return true
}) 
```

To access the request metadata as well as set response metadata, the handler or middleware method passes in two arguments, the request object (shown as `req` above) and the response object (shown as `res` above).

The `req` object maps to `MbRequest` and `res` maps to `MbResponse` class in C++.

### Middlewares
Middlewares in Mantis carries the same function signature as the request handler with just one tiny difference. The middlewares return a `bool` type, indicating whether or not the middleware executed successfully. That is;
- Return `true`: Middleware execution succeeded, proceed to the next handler and or handler.
- Return `false`: Middleware execution failed, abort request.

```js
function checkIfAuthenticated(req, res) {
    var authenticated = false;

    // Do your magic here
    var token = req.getHeader("Authorization", "", 0)
    // Validate token ...
    // Other magic?
    // authenticated = ....
    
    return authenticated
}

// Middleware is executed first before the handler
app.router().addRoute("POST", "/foo/bar", function (req, res) {}, checkIfAuthenticated)
```

> Warning
> Note that, middlewares are executed from the first to the last in that order. That is,
> `app.router().addRoute(...., middleware_1, middleware_2, function(req, res){ return true}, ...)` executing from `middleware_1` to `middleware_n` the finally invoking the handler.

### MbRequest Methods/Properties
- `req.hasHeader("Authorization")`: return true/false
- `req.getHeader("Authorization", "")`: Return Authorization value or default
- `req.hasQueryParam("key")`: return true/false
- `req.getQueryParam("key")`: Return header value given the key
- `req.hasPathParam("key")`: return true/false
- `req.getPathParam("key")`: Return header value given the key
- `req.isMultipartFormData()`: Return true if request type is of Multipart/FormData
- `req.json()`: Parsed JSON or multipart body. Throws on malformed JSON.
- `req.formData()`: Multipart parts (`name`, `filename`, `content_type`, `content`).
- `req.filesMetadata()`: File field metadata after `parseForm`.
- `req.parseForm(entityName)`: Map multipart fields onto an entity. No-op for JSON.
- `req.applyFileFieldModifiers(entityName, existing?)`: Apply `field+` / `field-` gallery updates. Pass the current record on PATCH.
- `req.writeFiles(entityName)` / `req.undoFiles(entityName)`: Persist or roll back uploaded files.
- `req.cookie(name)`, `req.bearerToken()`, `req.authToken()`: Cookie and bearer helpers.
- `req.isGuest()`, `req.isAdmin()`, `req.isUser()`: Auth state for this request.
- `req.body`: Get request body data
- `req.method`: Get request method ('GET', 'POST', ...)
- `req.path`: Get request path value
- `req.remoteAddr`: Remote request address
- `req.remotePort`: Remote request port
- `req.localAddr`: Local request address
- `req.localPort`: Local request port
- `req.hasKey("key")`: Returns true if the context store contains the given key.
- `req.set("key", value)`: Store in the context store the given key and value. Note only `int`, `float`, `double`, `strings` and `objects` are supported for now.
- `req.get("key")`: Get a value from the context store given the `key`.
- `req.getOr("key", "default value")`: Returns a value if `key` is in the context store else the default value.

### MbResponse Methods/Properties
- `res.hasHeader("Authorization")`: Check if a header `key` exists in the request header. Returns true or false.
- `res.header(key, default)`: Get header value for a given `key`, or `default` when missing. i.e 
```js
    const token = res.header("Authorization", "")
    const type = res.header("content-type", "text/plain")
```
- `res.setHeader("Cow", "Cow Value")`
- `res.redirect("http://some-url.com", 302)`
> **Note:** `res.redirect(url, status)` redirects a single in-flight request from inside a handler. To redirect a whole path without writing a handler, use `app.router().redirect(from, to[, status[, methods]])` (see [MbRouter](#mbrouter)).
- `res.setContent(content, content_type)`: i.e. `res.setContent("<html>...</html>", "text/html")`
- `res.setFileContent("/foo/file_path")`
- `res.send(200, "some data here", "text/plain")`
- `res.json(200, { a: 5 })`: encode a value as JSON. Pass an object or array, not a pre-encoded string.
- `res.html(200, "<html> ... </html>")`
- `res.text(200, "some text response")`
- `res.empty(204)`
- `res.body = "Some Data"`
- `res.body` -> returns `Some Data`

## Middlewares (C++ factories)

The global `middlewares` object exposes C++ middleware factories. Each factory returns a JS function with signature `(req, res) => bool` that runs under the script mutex:

- `middlewares.getAuthToken()`
- `middlewares.hydrateContextData()`
- `middlewares.resolveSchema()`, `resolveAuthEntity()`, `resolveEntity()`
- `middlewares.hasAccess(entity)`, `requireEntityAuth(entity)`, `requireAdminOrEntityAuth(entity)`
- `middlewares.requireAdminAuth()`, `requireGuestOnly()`, `hasEntityAccess()`
- `middlewares.requireExprEval(expr)`, `settingsFeatureGate(key)`
- `middlewares.rejectViewMutations()`
- `middlewares.envGate(envVar, blockWhenTruthy)`: HTTP 503 when `utils.strToBool` of that environment variable equals `blockWhenTruthy`.
- `middlewares.rateLimit(maxRequests, windowSeconds[, byUser])`: HTTP 429 after `maxRequests` in the window. `byUser` defaults to `false` (limit by IP). Pass `true` to limit by the authenticated user id, falling back to IP.

```js  
app.router().addRoute("GET", "/api/v1/custom/protected", handler,
    middlewares.getAuthToken(),
    middlewares.hydrateContextData()
);

// Shorthand notation
app.router().get("/api/v1/custom/protected", handler,
    middlewares.getAuthToken(),
    middlewares.hydrateContextData()
); 
```

## Utils (utility functions)
Mantis exposes an object `utils` which has the following utility functions.
- `utils.generateTimeBasedId()`
- `utils.generateReadableTimeId()`
- `utils.generateShortId(char_count)`
- `utils.getEnvOrDefault(key, default_value)`
- `utils.sanitizeFilename(file_name)`
- `utils.hashPassword(password)`
- `utils.verifyPassword(password, stored_password)`
- `utils.isAllowedFileExtension(extension)`
- `utils.safeContentType(extension)`
- `utils.strToBool(value)`
- `utils.encodeNameSqid(name)`: Sqids payload for a schema, field, or settings name. The payload is at least 8 characters and is stable across platforms.
- `utils.decodeNameSqid(encoded)`: Original name for a canonical payload, or `null` when the value is not a valid encoding. Schema ids are `mbt_` plus this payload; field ids use `mbf_`; the settings row uses `mbs_`.

### Files

`app.files()` manages the upload directory under the data directory.

- `createDir(entity)`, `renameDir(old, new)`, `deleteDir(entity)`
- `dirPath(entity, createIfMissing)`, `filePath(entity, filename)`
- `getFilePath(entity, filename)` returns the path, or `""` when the file is missing
- `fileExists(entity, filename)`, `removeFile(entity, filename)`
- `removeFiles(entity, files)` where `files` is an array of filenames
- `canonicalPath(path)`, `isCanonical(path)`, `baseDir()`
- `saveCustom(filename, content, ownerId?)` stores a `@scripts` file. When `ownerId` is omitted, the current route auth id is used.
- `listCustom(ownerId?)` lists custom catalog rows for that owner, or every owner when an admin route omits it
- `getCustom(filename)` returns the stored path, or `""` when missing
- `removeCustom(filename)` deletes the custom file and catalog row

### Realtime

`app.rt().notifyChange()` wakes the worker. `addDbHooks(entity)` and `dropDbHooks(entity)` install or remove the database triggers for one entity. Fan-out of a single event uses `app.router().broadcastChange(eventJson)`.

### Console

`console.log` and `console.info` write `[INFO]` lines to the server stdout. `console.trace` writes `[TRACE]` lines. These calls do not go through `app.logs()`.

### Lifecycle hooks

Define any of these functions in `main.mb.js`. A missing hook is ignored. An error inside a hook is printed and does not stop the server.

- `onServerStart()`: runs after scripts load, before the server listens.
- `onServerShutdown()`: runs after script workers are stopped and queued record hooks have run, and before the scripting engine is destroyed.
- `onRecordCreated(entity, recordId)`: runs after a record is created.
- `onRecordUpdated(entity, recordId)`: runs after a record is updated.

Record hooks are queued once the write is committed and run one at a time, in order, on a background thread. The write returns without waiting for its hook, so a slow hook does not delay the request and a failing hook does not undo the write. A hook has no request context, and the record may have changed or been deleted by the time the hook reads it.

Up to 10,000 events can wait in the queue. Further events are dropped with a warning in the log. On a clean shutdown, MantisBase runs the queued hooks before it closes the database. The queue is in memory, so pending hooks are lost if the process stops abruptly.

```js
function onServerStart() {
    console.log("scripts ready");
}

function onRecordCreated(entity, recordId) {
    console.log(entity + " " + recordId);
}
```

### Workers

`workers.run(path)` runs a script file on a background thread and returns a handle. The path is resolved from the scripts directory. A missing file, or a path that leaves that directory, throws `Cannot find script '<path>'`.

Each worker gets its own heap, `require`, `requests`, `app`, `console`, and `utils`. It does not get `app.router()`, request objects, or response objects, so it cannot register routes. At most 32 workers can run at once.

The handle methods are:

| Method | Meaning |
|---|---|
| `running()` | `true` while the worker thread is still executing |
| `error()` | Empty when the script finished cleanly, otherwise the error text |
| `path()` | Absolute path of the script |
| `stop()` | Asks the worker to stop. The script must check `workers.stopping()` |
| `join()` | Waits until the worker finishes and returns `true` |
| `join(timeoutMs)` | Waits up to `timeoutMs` and returns `false` if the worker is still running |

`workers.stopping()` is `true` on a worker thread after `stop()` or server shutdown. On the main script it is `false`. A worker that loops must check `workers.stopping()` and return. The runtime cannot interrupt a tight JavaScript loop.

Before the app exits, MantisBase asks every worker to stop and joins every worker thread. `onServerShutdown()` runs after that join. A worker blocked in `requests` finishes that call, then sees the stop flag on the next `workers.stopping()` check.

```js
const worker = workers.run("jobs/sync.js");
worker.join();
if (worker.error())
    console.log(worker.error());
```

```js
// scripts/jobs/sync.js
while (!workers.stopping()) {
    const health = requests.get("http://127.0.0.1:" + app.port + "/api/v1/health");
    if (!health.ok)
        console.log(health.error);
}
```

### HTTP client

The global `requests` object is a blocking client with a `fetch`-shaped response. It is separate from `app.router()`, whose `get`, `post`, `put`, `patch`, and `delete` methods register routes. It does not expose the server's HTTP library.

Each call is independent. `requests.get(url, options)` builds one request from that URL and those options, then returns a new response object. Headers, cookies, and timeouts from one call are not reused by the next call. The shared piece is the network thread, not request state.

Calls block the calling script until the response completes or the timeout expires. Network I/O runs on a separate thread, so a script can request this same server's routes, including `/api/v1/health` and `/api/v1/realtime`. Inside a route handler, middleware, or record hook, other JavaScript runs during the wait, so the target can be another script route. See [Thread safety](#thread-safety) for the cases that keep the lock.

A transport failure, a bad URL, or a timeout does not throw. The response has `status` `0` and a non-empty `error`. HTTP error statuses such as `404` or `405` still complete: `ok` is `false`, `status` is the HTTP code, and `error` is empty.

`fetch(url, options)` and the `get`, `post`, `put`, `patch`, and `delete` helpers (`del` is the same as `delete`) return:

| Field | Meaning |
|---|---|
| `ok` | `true` when `status` is 2xx and `error` is empty |
| `status` | HTTP status, or `0` when the request did not complete |
| `statusText` | Short reason, such as `OK` |
| `url` | Final URL after redirects |
| `headers` | Response headers, names in lowercase |
| `body` | Response text. Binary bodies are base64 and `encoding` is `"base64"` |
| `bytes` | Body size in bytes |
| `error` | Empty on success, otherwise a transport or URL error |

`options` is an object:

- `method`: used by `fetch`. The helpers set this themselves.
- `headers`: object of strings.
- `query`: object appended to the query string.
- `json`: encoded as JSON and sent as `application/json`.
- `form`: object encoded as `application/x-www-form-urlencoded`.
- `body`: raw string.
- `timeout`: milliseconds. The default is 30 seconds. `0` waits without a limit. The maximum is 600000 (10 minutes). A negative value is treated as `0`.
- `redirects`: how many redirects to follow, from 0 to 10. The default is 5. `301`, `302`, and `303` continue as `GET`. `307` and `308` keep the method and body.
- `insecure`: `true` skips TLS certificate checks.

`json`, `form`, and `body` are alternatives. When more than one is set, `json` wins, then `form`, then `body`. A response body larger than 8 MB is rejected with an error. `download` allows up to 32 MB.

```js
const health = requests.get("http://127.0.0.1:" + app.port + "/api/v1/health");
const created = requests.post("https://example.com/api/v1/entities/notes", {
    headers: { Authorization: "Bearer " + token },
    json: { title: "Hello" },
    timeout: 5000
});
const note = JSON.parse(created.body);
```

`download(url, path, options)` writes the response body to `path` and returns the same object plus `path`, without copying the body into the script. Parent directories are created. The body is written when the transport succeeds, including for a non-2xx status. `upload(url, path, options)` sends `path` as `multipart/form-data`. The default method is `POST`. `field` defaults to `"file"`. `filename` and `contentType` override the file part. `fields` is an object of extra form fields. `sent` is the number of file bytes read. A missing file returns `error` and does not throw.

`webSocket(url, options)` accepts `ws`, `wss`, `http`, or `https`. `http` is opened as `ws`, and `https` as `wss`. The call blocks until the handshake finishes or `options.timeout` expires. The handshake default is 10 seconds. `connected()` is `true` after the handshake. `send(text)` and `sendJson(value)` write a text frame and return `false` when the socket is not open. `receive(timeoutMs)` returns `{ type, data }` or `null` on timeout. The default receive timeout is 30 seconds. `type` is `text`, `binary`, `ping`, `pong`, or `close`. Binary frames set `encoding` to `"base64"`. `close()` ends the socket. `error()` is empty after a successful handshake.

Incoming frames are queued on the network thread, up to 256 messages. The oldest frame is dropped when the queue is full. JavaScript has no `onmessage` callback. Call `receive` to take the next frame. While `receive` waits inside a route handler, middleware, or record hook, other JavaScript can run. Frames that arrive during the wait are returned by that call or by a later `receive`.

`eventSource(url, options)` reads a Server-Sent Events stream over `http` or `https`. The call blocks until response headers arrive or `options.timeout` expires. The header default is 10 seconds. `next(timeoutMs)` returns `{ event, data, id }` or `null` on timeout. The default `next` timeout is 30 seconds. `event` defaults to `"message"`. When the stream ends or fails, `next` returns `{ closed: true, error }`. `close()` ends the stream. `error()` is set when the connection fails. As with WebSocket, events are queued and delivered only when the script calls `next`.

```js
const ws = requests.webSocket("ws://127.0.0.1:" + app.port + "/api/v1/realtime/ws");
const welcome = ws.receive(5000);
ws.sendJson({ type: "subscribe", topics: ["notes"] });
ws.close();

const stream = requests.eventSource("http://127.0.0.1:" + app.port + "/api/v1/realtime");
const connected = stream.next(5000);
stream.close();
```

## Migrations

CLI migrations are JavaScript files in the migrations directory. Each file calls `migrate(up, down?)` once. Use `function` callbacks; Duktape does not parse arrow functions.

```js
migrate(function (app) {
    app.schemas.create({
        name: "posts",
        type: "base",
        fields: [{ name: "title", type: "string", required: true }],
        rules: { list: { mode: "public" }, get: { mode: "public" }, add: { mode: "auth" }, update: { mode: "auth" }, delete: { mode: "auth" } }
    });
    app.db().query("UPDATE posts SET title = 'untitled' WHERE title = ''");
}, function (app) {
    app.schemas.drop("posts");
});
```

`app.schemas.create(schema)`, `app.schemas.update(name, patch)`, and `app.schemas.drop(name)` write entity tables, `mb_tables`, and API routes. `app.db().query` runs on the same transaction as the rest of that file. Pending files apply automatically on app start. `mantisbase migrate diff` writes the next file from the live schema. With `--automigrate`, or when debug/`--dev` is on, each schema change writes that file automatically. See [CLI migrate](cmd.md#migrate).

`app.rt().createChannel({ name, publish, subscribe })` creates an in-memory channel. Inside a route, the bound request auth is the channel owner. `publishChannel(name, payload)` fans the payload out to subscribers. `deleteChannel(name)` removes a channel owned by the caller.