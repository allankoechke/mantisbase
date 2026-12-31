---
title: Data and services
description: Use entities, the database, and server services from JavaScript.
group: scripting
order: 260
label: Data and services
---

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

`app.settings()` reads and writes the same configuration record as the admin dashboard (**Settings** at `/mb/settings`) and `PATCH /api/v1/sys/settings/config`. SMTP changes take effect on the mailer immediately. See [SMTP](../sys/settings.md#smtp) for field names, TLS modes, and the password mask.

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

## Files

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

## Realtime

`app.rt().notifyChange()` wakes the worker. `addDbHooks(entity)` and `dropDbHooks(entity)` install or remove the database triggers for one entity. Fan-out of a single event uses `app.router().broadcastChange(eventJson)`.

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

## Console

`console.log` and `console.info` write `[INFO]` lines to the server stdout. `console.trace` writes `[TRACE]` lines. These calls do not go through `app.logs()`.
