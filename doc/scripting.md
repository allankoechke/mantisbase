@page docs_scripting Scripting

On server startup, MantisBase loads JavaScript from your configured scripts directory. The primary entry file is **`main.mb.js`**. If that file is missing, MantisBase falls back to **`index.mantis.js`** and logs a deprecation warning.

To embed the server in Python instead of extending it with JavaScript, see the [Python Bindings](python.md) guide.

Scripts run once at startup. Custom routes registered via `app.router().addRoute()` are stored in the Duktape heap and invoked by the C++ HTTP layer when matching requests arrive.

The scripts directory is resolved as follows:
- By default: a `scripts` folder next to the `mantisbase` binary
- Override with `--scriptsDir /some/path` (see [Command-line options](@ref docs_cmd))

### Modules

`require(id)` loads a CommonJS module and returns `module.exports`. A missing module throws `Cannot find module '<id>'`.

- `require("messaging")` looks for `messaging`, `messaging.js`, or `messaging/index.js` in the scripts directory, then in `scripts/node_modules`.
- `require("./helper")` is resolved from the file that called `require`.
- A package directory may set `"main"` in `package.json`. Otherwise `index.js` is used.
- Loaded modules are cached. A module can assign `module.exports` or add properties to `exports`.

```js
const ms = require("messaging");
ms.call_func();
ms.ClassDef();
```

```js
// scripts/messaging.js
function call_func() {}
function ClassDef() {}
module.exports = { call_func: call_func, ClassDef: ClassDef };
```

### Type hinting

Copy `mantisbase.d.ts` (repo root) next to your scripts for autocompletion and inline docs in VS Code, Cursor, and other editors with JavaScript type checking:

```bash
cp mantisbase.d.ts ./scripts/
```

It covers the whole JS surface: `app` (router, db, settings, auth, API keys, OAuth, mailer, files, logs, realtime, http), `require`, `middlewares`, `utils`, `console`, request/response objects, and the `onServerStart` / `onRecordCreated` / `onRecordUpdated` lifecycle hooks.

### Build and runtime switches

| Switch | Effect |
|---|---|
| `MB_SCRIPTING_ENABLED=ON` (CMake) | Compile Duktape bindings into the binary |
| `--disable-scripting` / `--no-scripting` | Skip VM init and script load at runtime |
| `MB_SCRIPTING_DISABLED=1` | Same as `--disable-scripting` |

### Thread safety

All JavaScript execution uses a **single Duktape context** guarded by a mutex. JavaScript routes run on a worker thread, not the server event loop, so a script can call back into this server with `app.http()`. Keep handlers fast. A script route must not request another script route, because the script lock is held until the call returns.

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
- `app.files()`: Entity upload directories (`createDir`, `dirPath`, `filePath`, `removeFile`, `fileExists`).
- `app.logs()`: Structured logging (`info`, `warn`, `error`, `critical`, `debug`, `trace`). `error` and `critical` both record a critical log. `info`, `warn`, and `critical` are queued into the log database. `debug` and `trace` stay on the console unless `databaseDebugLogs` is true.
- `app.rt()`: Realtime change notifications (`notifyChange`, `addDbHooks`, `dropDbHooks`).
- `app.loadScript(path)`: Load an additional script relative to `scriptsDir`.
- `app.http()`: Outbound HTTP, file upload and download, WebSocket, and Server-Sent Events. See [HTTP client](#http-client).

### Settings

`app.settings()` reads and writes the same configuration record as the admin dashboard (**Settings** at `/mb/settings`) and `PATCH /api/v1/sys/settings/config`. SMTP changes take effect on the mailer immediately. See [SMTP](api.md#smtp) for field names, TLS modes, and the password mask.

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
const token = auth.createToken(JSON.stringify({ id: "user123", table: "users" }), 3600);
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

`auth.apiKey()` creates and lists keys. `permissions` is an array, or `null` for none. `expiresAt` is empty when the key does not expire. `create` returns an object that includes the raw `key` once.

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
- `db.query(sql_query, [bind objects])`: Execute SQL on a newly leased session. The first argument is the SQL, followed by optional bind objects.
- `db.queryOn(session, sql_query, [bind objects])`: Execute SQL on a session you already leased. Use this inside `begin` / `commit` / `rollback`. `db.query` cannot see that transaction, because it leases a different connection.

```js
const db = app.db();
const items = db.query("SELECT * FROM mb_settings");
console.log("Settings: ", JSON.stringify(items));

// Find a specific data or value based on some column
// The bind value name in SQL (`:id` here) should match the bind's object key `id`
const r = db.query("SELECT * FROM mb_settings WHERE id = :id", { id: "12509202836555480207" });
// db.query("SELECT * FROM __settings WHERE id = :id && updated = :updated", { id: "12509202836555480207" }, { updated: "2025-10-24 01:32:49" });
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
    res.json(200, JSON.stringify({a: 5, b: 4}))
}) 

// With one or more middlewares
app.router().addRoute("GET", "/test", function (req, res){
    // Request Handler Method
    res.json(200, JSON.stringify({a: 5, b: 4}))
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
> **Note:** `res.redirect(url, status)` redirects a single in-flight request from inside a handler. To redirect a whole path without writing a handler, use `app.router().redirect(from, to[, status[, methods]])` (see [MbRouter](#router)).
- `res.setContent(content, content_type)`: i.e. `res.setContent("<html>...</html>", "text/html")`
- `res.setFileContent("/foo/file_path")`
- `res.send(200, "some data here", "text/plain")`
- `res.json(200, "{\"a\": 5}")`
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

### Files

`app.files()` manages the upload directory under the data directory.

- `createDir(entity)`, `renameDir(old, new)`, `deleteDir(entity)`
- `dirPath(entity, createIfMissing)`, `filePath(entity, filename)`
- `getFilePath(entity, filename)` returns the path, or `""` when the file is missing
- `fileExists(entity, filename)`, `removeFile(entity, filename)`
- `removeFiles(entity, files)` where `files` is an array of filenames
- `canonicalPath(path)`, `isCanonical(path)`, `baseDir()`

### Realtime

`app.rt().notifyChange()` wakes the worker. `addDbHooks(entity)` and `dropDbHooks(entity)` install or remove the database triggers for one entity. Fan-out of a single event uses `app.router().broadcastChange(eventJson)`.

### HTTP client

`app.http()` is a blocking client with a `fetch`-shaped response. It does not expose the server's HTTP library. Calls run on a separate network thread, so a script can request this same server. A script route holds the script lock until the call returns, so it must not request another route that also runs JavaScript.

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
- `timeout`: milliseconds. The default is 30 seconds. `0` waits without a limit.
- `redirects`: how many redirects to follow, from 0 to 10. The default is 5. `301`, `302`, and `303` continue as `GET`. `307` and `308` keep the method and body.
- `insecure`: `true` skips TLS certificate checks.

```js
const http = app.http();
const health = http.get("http://127.0.0.1:" + app.port + "/api/v1/health");
const created = http.post("https://example.com/api/v1/entities/notes", {
    headers: { Authorization: "Bearer " + token },
    json: { title: "Hello" },
    timeout: 5000
});
const note = JSON.parse(created.body);
```

`download(url, path, options)` writes the response body to `path` and returns the same object plus `path`, without copying the body into the script. `upload(url, path, options)` sends `path` as `multipart/form-data`. `field` defaults to `"file"`. `filename` and `contentType` override the file part. `fields` is an object of extra form fields. `sent` is the number of file bytes read.

`webSocket(url, options)` accepts `ws`, `wss`, `http`, or `https`. `http` is opened as `ws`, and `https` as `wss`. `connected()` is `true` after the handshake. `send(text)` and `sendJson(value)` write a text frame. `receive(timeoutMs)` returns `{ type, data }` or `null` on timeout. `type` is `text`, `binary`, `ping`, `pong`, or `close`. Binary frames set `encoding` to `"base64"`. `close()` ends the socket. `error()` is empty after a successful handshake.

`eventSource(url, options)` reads a Server-Sent Events stream. `next(timeoutMs)` returns `{ event, data, id }` or `null` on timeout. `event` defaults to `"message"`. `close()` ends the stream. `error()` is set when the connection fails.

```js
const ws = http.webSocket("ws://127.0.0.1:" + app.port + "/api/v1/realtime/ws");
const welcome = ws.receive(5000);
ws.sendJson({ type: "subscribe", topics: ["notes"] });
ws.close();

const stream = http.eventSource("http://127.0.0.1:" + app.port + "/api/v1/realtime");
const connected = stream.next(5000);
stream.close();
```