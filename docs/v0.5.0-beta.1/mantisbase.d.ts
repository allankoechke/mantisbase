/**
 * MantisBase JavaScript API type definitions.
 *
 * Copy this file next to your server scripts (the `scripts` directory next to
 * the `mantisbase` binary, or your custom `--scriptsDir`) to get type hinting,
 * autocompletion, and inline docs in editors that support TypeScript-style
 * checking of JavaScript (VS Code, Cursor, etc.).
 *
 * Requires MantisBase built with `MB_SCRIPTING_ENABLED=ON`.
 * Entry script: `main.mb.js`.
 *
 * This file is types-only: it is never executed by the server.
 * @see doc/scripting.md for the full scripting guide.
 */

/** HTTP methods accepted by `MbRouter.addRoute`. */
type MbHttpMethod = "GET" | "POST" | "PATCH" | "PUT" | "DELETE";

/** 3xx status codes accepted by `MbRouter.redirect` / `MbResponse.redirect`. */
type MbRedirectStatus = 300 | 301 | 302 | 303 | 304 | 307 | 308;

/** Route handler: receives the request and response objects. */
type MbHandler = (req: MbRequest, res: MbResponse) => void;

/**
 * Route middleware: same signature as a handler but returns a boolean.
 * - `true`: continue to the next middleware / handler.
 * - `false`: abort route execution (the middleware should set the response).
 */
type MbMiddleware = (req: MbRequest, res: MbResponse) => boolean;

/** Method constraint for `MbRouter.redirect`: one method or a list (`[]` allows all). */
type MbRedirectMethods = string | string[];

/** A database bind object for `db.query(sql, ...binds)` (`:name` <-> `name`). */
type MbDbBinds = Record<string, any>;

/**
 * Result of `db.query(...)`:
 * - `null` when no rows match,
 * - a single row object when exactly one row matches,
 * - an array of row objects otherwise.
 */
type MbQueryResult = any;

/** Global application object. */
interface MantisBaseApp {
    /** HTTP server host (`0.0.0.0` by default). */
    host: string;
    /** HTTP server port (`7070` by default). */
    port: number;
    /** Database connection pool size (2 for SQLite, 10 for PostgreSQL). */
    poolSize: number;
    /** Directory for serving static files (html, css, js, ...). */
    publicDir: string;
    /** Directory for SQLite files and file assets linked in records. */
    dataDir: string;
    /** Developer mode flag (logs trace information). Read-only. */
    readonly devMode: boolean;
    /** Database type in use (`sqlite3` by default). Read-only. */
    readonly dbType: string;
    /** Secret key used to sign JWT tokens. Read-only. */
    readonly secretKey: string;
    /** Running MantisBase version. Read-only. */
    readonly version: string;

    /** Close the application gracefully. */
    close(): void;
    /** Close the application gracefully with an exit code and reason. */
    quit(exitCode: number, reason: string): void;
    /** Database unit instance. */
    db(): MbDatabase;
    /** Router unit instance. */
    router(): MbRouter;
    /** Key/value app configuration unit. */
    settings(): MbSettings;
    /** JWT and session helpers unit. */
    auth(): MbAuth;
    /** File path helpers for entity uploads unit. */
    files(): MbFiles;
    /** Structured logging unit. */
    logs(): MbLogs;
    /** Realtime change notifications unit. */
    rt(): MbRealtime;
    /** Outbound SMTP mailer. */
    mailer(): MbMailer;
    /**
     * Entity CRUD handle. In-process calls skip HTTP access rules, same as Python.
     * Throws when the entity does not exist.
     */
    entity(name: string): MbEntity;
    /** `true` when an entity schema with `name` is loaded. */
    hasEntity(name: string): boolean;
    /** Migration-only schema helpers. Present while a JS migration callback runs. */
    schemas: MbMigrationSchemas;
    /** Load an additional script relative to `scriptsDir`. */
    loadScript(path: string): void;
}

/** Entity handle returned by `app.entity(name)`. */
interface MbEntity {
    readonly id: string;
    readonly name: string;
    readonly type: string;
    schema(): object;
    fields(): object[];
    create(record: object, opts?: object): object;
    list(opts?: MbEntityListOpts): object[];
    listPage(opts?: MbEntityListOpts): { items: object[]; has_more: boolean };
    /** `null` when the record is missing. */
    read(id: string, opts?: MbEntityReadOpts): object | null;
    update(id: string, data: object, opts?: object): object;
    remove(id: string): void;
    count(filter?: object): number;
    createMany(records: object[]): MbEntityBatchResult;
    updateMany(records: object[]): MbEntityBatchResult;
    removeMany(ids: Array<string | { id: string }>): MbEntityBatchResult;
}

interface MbEntityListOpts {
    pagination?: { limit?: number; after?: string };
    filter?: object | string;
    sort?: string;
    fields?: string | string[];
    expand?: string | string[];
    decrypt_secrets?: boolean;
}

interface MbEntityReadOpts {
    fields?: string | string[];
    expand?: string | string[];
    keep_passwords?: boolean;
    decrypt_secrets?: boolean;
}

interface MbEntityBatchResult {
    items: object[];
    ok: number;
    failed: number;
}

/** Router unit returned by `app.router()`. */
interface MbRouter {
    /**
     * Register a route for `method` on `path` (must start with `/`)
     * with `handler` and optional middlewares (run in order).
     */
    addRoute(method: MbHttpMethod, path: string, handler: MbHandler, ...middlewares: MbMiddleware[]): void;
    /** Shorthand for `addRoute("GET", ...)`. */
    get(path: string, handler: MbHandler, ...middlewares: MbMiddleware[]): void;
    /** Shorthand for `addRoute("POST", ...)`. */
    post(path: string, handler: MbHandler, ...middlewares: MbMiddleware[]): void;
    /** Shorthand for `addRoute("PUT", ...)`. */
    put(path: string, handler: MbHandler, ...middlewares: MbMiddleware[]): void;
    /** Shorthand for `addRoute("PATCH", ...)`. */
    patch(path: string, handler: MbHandler, ...middlewares: MbMiddleware[]): void;
    /** Shorthand for `addRoute("DELETE", ...)`. Bracket notation (`router["delete"](...)`) also works. */
    delete(path: string, handler: MbHandler, ...middlewares: MbMiddleware[]): void;
    /**
     * Redirect requests from `from` to `to` (relative path or absolute URL)
     * without a handler.
     * @param status 3xx status code (default `302`).
     * @param methods method name or array of method names allowed for the
     * redirect (default `["GET"]`; pass `[]` to allow all methods).
     */
    redirect(from: string, to: string, status?: MbRedirectStatus, methods?: MbRedirectMethods): void;
    /** Push a change event (JSON string) to all realtime subscribers. */
    broadcastChange(eventJson: string): void;
}

/** Incoming request object (`MbRequest` in C++). */
interface MbRequest {
    /** Raw request body. */
    readonly body: string;
    /** Request method (`GET`, `POST`, ...). */
    readonly method: string;
    /** Request path. */
    readonly path: string;
    /** Remote peer address. */
    readonly remoteAddr: string;
    /** Remote peer port. */
    readonly remotePort: number;
    /** Local server address. */
    readonly localAddr: string;
    /** Local server port. */
    readonly localPort: number;

    /** `true` when the `Authorization`-style header `key` exists. */
    hasHeader(key: string): boolean;
    /** Header value for `key`, or `def` when missing. */
    getHeader(key: string, def?: string): string;
    /** `true` when query param `key` exists. */
    hasQueryParam(key: string): boolean;
    /** First query param value for `key`. */
    getQueryParam(key: string): string;
    /** `true` when route path param `key` exists (e.g. `:id`). */
    hasPathParam(key: string): boolean;
    /** Route path param value for `key`. */
    getPathParam(key: string): string;
    /** `true` when the request body is `multipart/form-data`. */
    isMultipartFormData(): boolean;
    /** Parsed JSON or multipart body. Throws on malformed JSON. */
    json(): any;
    /** Multipart parts. Empty for non-multipart bodies. */
    formData(): Array<{ name: string; filename: string; content_type: string; content: string }>;
    /** File field metadata after `parseForm`. */
    filesMetadata(): object;
    /** Map multipart fields onto `entityName`. No-op for JSON bodies. */
    parseForm(entityName: string): void;
    /** Persist uploaded files for `entityName`. */
    writeFiles(entityName: string): void;
    /** Remove files written by `writeFiles` after a failed write. */
    undoFiles(entityName: string): void;
    /** Apply `field+` / `field-` gallery modifiers. Pass the existing record on PATCH. */
    applyFileFieldModifiers(entityName: string, existing?: object): void;
    cookie(key: string): string;
    bearerToken(): string;
    authToken(): string;
    isGuest(): boolean;
    isAdmin(): boolean;
    isUser(): boolean;

    /** `true` when the per-request context store contains `key`. */
    hasKey(key: string): boolean;
    /** Store `value` in the per-request context store (int, float, double, string, object). */
    set(key: string, value: any): void;
    /** Read `value` from the per-request context store. */
    get(key: string): any;
    /** Read `key` from the context store, or `defaultValue` when missing. */
    getOr(key: string, defaultValue: any): any;
}

/** Outgoing response object (`MbResponse` in C++). */
interface MbResponse {
    /** Response body. */
    body: string;

    /** `true` when response header `key` exists. */
    hasHeader(key: string): boolean;
    /** Response header value for `key`, or `def` when missing. */
    header(key: string, def?: string): string;
    /** Set response header `key` to `value`. */
    setHeader(key: string, value: string): void;
    /**
     * Redirect this in-flight request to `url` with `status` (default `302`).
     * For whole-path redirects without a handler, see `MbRouter.redirect`.
     */
    redirect(url: string, status?: MbRedirectStatus): void;
    /** Set the response body with an explicit content type. */
    setContent(content: string, contentType: string): void;
    /** Stream a file from disk as the response body. */
    setFileContent(path: string): void;
    /** Send a response with `status`, `data`, and `contentType`. */
    send(status: number, data?: string, contentType?: string): void;
    /** Encode `data` as JSON and send it. Pass an object or array, not a pre-encoded string. */
    json(status: number, data: any): void;
    /** Send an HTML body. */
    html(status?: number, data?: string): void;
    /** Send a plain-text body. */
    text(status?: number, data?: string): void;
    /** Send an empty body (default `204 No Content`). */
    empty(status?: number): void;
}

/** Schema helpers exposed as `app.schemas` during JS migrations. */
interface MbMigrationSchemas {
    /** Create an entity from a schema object. */
    create(schema: object): object;
    /** Patch an existing entity by name. Field ids are filled in from the current schema when omitted. */
    update(name: string, patch: object): object;
    /** Drop an entity by name. */
    drop(name: string): void;
}

/**
 * Register a migration. Call once per `*.js` file in the migrations directory.
 * `up` is required. `down` is required only to roll the file back.
 */
declare function migrate(
    up: (app: MantisBaseApp) => void,
    down?: (app: MantisBaseApp) => void
): void;

/** Database unit returned by `app.db()`. */
interface MbDatabase {
    /** `true` when connected to the database. Read-only. */
    readonly connected: boolean;
    /** Lease a database session for executing SQL directly. */
    session(): MbDbSession;
    /**
     * Execute `sql` with optional `:named` bind objects.
     * @example db.query("SELECT * FROM __settings WHERE id = :id", { id: "123" })
     */
    query(sql: string, ...binds: MbDbBinds[]): MbQueryResult;
    /**
     * Execute `sql` on a session from `session()`.
     * `begin` / `commit` / `rollback` apply to this call.
     * Outside a migration, `query` leases a different connection and stays outside that transaction.
     * During a JS migration, `query` uses the migration transaction session.
     */
    queryOn(session: MbDbSession, sql: string, ...binds: MbDbBinds[]): MbQueryResult;
}

/** Leased database session (`soci::session` in C++). */
interface MbDbSession {
    /** Release the leased session back to the pool. */
    close(): void;
    /** Reconnect the session. */
    reconnect(): void;
    /** `true` when the session is connected. Read-only. */
    readonly connected: boolean;
    begin(): void;
    commit(): void;
    rollback(): void;
    getQuery(): string;
    getLastQuery(): string;
    getLastQueryContext(): string;
    gotData(): boolean;
    getBackendName(): string;
    emptyBlob(): any;
}

/** Key/value app configuration unit returned by `app.settings()`. */
interface MbSettings {
    /**
     * Read a setting as a JSON-encoded string.
     * `smtp.password` is `"********"` when a password is stored.
     */
    get(key: string): string;
    /**
     * Write a setting (value as a JSON-encoded string), persist it, and apply it.
     * SMTP updates take effect on the mailer immediately.
     * Pass `"********"` for `smtp.password`, or omit it, to keep the stored password.
     * Pass `""` to clear it.
     */
    set(key: string, jsonValue: string): void;
    /** All configs as a JSON-encoded string. `smtp.password` is redacted to `"********"`. */
    configs(): string;
    /** Reload configs from the database and apply them (mailer and CORS). */
    reload(): void;
}

/** JWT and session helpers unit returned by `app.auth()`. */
interface MbAuth {
    /** Create a JWT from a JSON-encoded claims string. Returns the token. */
    createToken(claimsJson: string, timeoutSeconds?: number): string;
    /** Verify a token. Returns the claims as a JSON-encoded string. */
    verifyToken(token: string): string;
    /** Revoke a session. Returns `true` on success. */
    deleteSession(sessionId: string): boolean;
    /** Refresh a session. Returns the new state as a JSON-encoded string. */
    refreshSession(oldSessionId: string, entityName: string, userId: string): string;
    /** Session timeout in seconds for `entityName` (or set it when `timeout` is given). */
    sessionTimeoutSeconds(entityName: string, timeout?: number): number;
    /** Email a one-time sign-in code. Returns `{ sent: true }`. */
    requestLoginOtp(entityName: string, email: string): { sent: boolean };
    /** Exchange a one-time sign-in code for a session. Returns `{ token, user }`. */
    loginWithOtp(entityName: string, email: string, otp: string): { token: string; user: any };
    /** Throw when the entity requires a verified email and `user` is unverified. */
    rejectUnverifiedLogin(entityName: string, user: any): void;
    /** Email a verification link for an existing account. Missing SMTP is ignored. */
    notifyEmailVerification(entityName: string, userId: string): void;
    /** Email a verification link. Unknown addresses return `{ sent: true }` and send nothing. */
    requestEmailVerification(entityName: string, email: string, requestHost: string): { sent: boolean };
    /** Mark the account verified. Returns `{ verified: true }`. */
    confirmEmailVerification(entityName: string, token: string): { verified: boolean };
    /** Email a password-reset link. Unknown addresses return `{ sent: true }` and send nothing. */
    requestPasswordReset(entityName: string, email: string, requestHost: string): { sent: boolean };
    /** Set a new password from a live reset link. Returns `{ reset: true }`. */
    confirmPasswordReset(entityName: string, token: string, newPassword: string): { reset: boolean };
    /** API key manager. */
    apiKey(): MbApiKeys;
    /** OAuth provider and login manager. The encryption key is not exposed. */
    oauth(): MbOAuth;
}

/** API keys returned by `app.auth().apiKey()`. */
interface MbApiKeys {
    /**
     * Create an entity key. `permissions` is an array of capability strings, or `null` for the owner's full access.
     * `expiresAt` is empty when the key does not expire.
     * The returned object includes the raw `key` once.
     */
    create(entityName: string, userId: string, label: string, permissions: any[] | null, expiresAt: string): any;
    /** Key metadata for one user. Raw secrets are omitted. */
    list(entityName: string, userId: string): any[];
    /** Revoke a key owned by `userId`. Pass `""` for `userId` to skip the owner check. */
    revoke(keyId: string, entityName: string, userId: string): boolean;
    /** Revoke any key by id. */
    revokeById(keyId: string): boolean;
    /** Admin key metadata. */
    listAdmin(): any[];
    /** Create an admin key. The returned object includes the raw `key` once. */
    createAdmin(userId: string, label: string, permissions: any[] | null, expiresAt: string): any;
    /** Revoke an admin key by id. */
    revokeAdmin(keyId: string): boolean;
}

/** OAuth manager returned by `app.auth().oauth()`. */
interface MbOAuth {
    /** Authorize URL plus server-side PKCE state. */
    authorizeUrl(entityName: string, providerName: string, redirectUri: string): any;
    /** Exchange a callback `code` and `state` for a session. */
    handleCallback(entityName: string, providerName: string, code: string, state: string): any;
    /** Link an OAuth identity to an authenticated user. */
    linkAccount(entityName: string, userId: string, providerName: string, code: string, state: string): any;
    /** Unlink a provider from a user. */
    unlinkAccount(entityName: string, userId: string, providerName: string): boolean;
    /** Identities linked to `userId`. */
    linkedAccounts(entityName: string, userId: string): any[];
    /** Providers enabled for an entity. */
    providers(entityName: string): any[];
    /** Create a provider (`name`, `client_id`, `client_secret`, ...). */
    addProvider(provider: any): any;
    /** Patch a provider. */
    updateProvider(providerId: string, updates: any): any;
    /** Delete a provider. */
    removeProvider(providerId: string): boolean;
    /** All configured providers. */
    listProviders(): any[];
    /** Allow a provider on an entity. */
    enableProvider(entityName: string, providerId: string): any;
    /** Remove a provider from an entity. */
    disableProvider(entityName: string, providerId: string): boolean;
}

/** Outbound SMTP mailer returned by `app.mailer()`. */
interface MbMailer {
    /** `true` when SMTP host and from-address are set. */
    isConfigured(): boolean;
    /** SMTP settings. A stored password is `"********"`. */
    config(): { host: string; port: number; user: string; password: string; from: string; tls: boolean };
    /**
     * Apply an SMTP object (`host`, `port`, `user`, `password`, `from`, `tls`).
     * Passing the `"********"` password mask keeps the stored password.
     */
    configure(smtp: any): void;
    /** Read the `smtp` object from a settings document. */
    applySettings(configs: any): void;
    /** Deliver one message. Mock hosts are captured by `sentMessages`. */
    send(to: string, subject: string, html: string, text: string): boolean;
    /** Send the fixed test message to `to`. */
    sendTest(to: string): boolean;
    /** Render `name` with an object of string variables, or `null` for none. */
    loadTemplate(name: string, variables: Record<string, string> | null): string;
    /** `true` when `email` is still under `maxPerHour` (both arguments are required). */
    checkRateLimit(email: string, maxPerHour: number): boolean;
    /** Mock-transport messages. */
    sentMessages(): { to: string; subject: string; html: string; text: string }[];
    clearSentMessages(): void;
    clearRateLimits(): void;
}

/** File path helpers for entity uploads, returned by `app.files()`. */
interface MbFiles {
    /** Directory for `entityName` uploads (created when `createIfMissing`). */
    dirPath(entityName: string, createIfMissing?: boolean): string;
    /** Absolute path of `filename` under `entityName`. */
    filePath(entityName: string, filename: string): string;
    /** Resolved path of `filename` under `entityName`, or empty when missing. */
    getFilePath(entityName: string, filename: string): string;
    /** Delete `filename` under `entityName`. Returns `true` on success. */
    removeFile(entityName: string, filename: string): boolean;
    /** Create the upload directory for `entityName`. */
    createDir(entityName: string): void;
    /** Rename an entity upload directory, creating it when the old one is missing. */
    renameDir(oldEntityName: string, newEntityName: string): void;
    /** Delete an entity upload directory and its files. */
    deleteDir(entityName: string): void;
    /** Delete every filename in `files`. */
    removeFiles(entityName: string, files: string[]): void;
    /** `true` when `filename` exists under `entityName`. */
    fileExists(entityName: string, filename: string): boolean;
    /** Canonical path, or throws when it escapes the files directory. */
    canonicalPath(path: string): string;
    /** `true` when `path` is inside the files directory. */
    isCanonical(path: string): boolean;
    /** Absolute files directory (`<dataDir>/files`). */
    baseDir(): string;
    /** Store a custom `@scripts` file. Uses the current route auth id when `ownerId` is omitted. */
    saveCustom(filename: string, content: string, ownerId?: string): Record<string, unknown>;
    /** List custom catalog rows. */
    listCustom(ownerId?: string): Record<string, unknown>[];
    /** Stored custom file path, or empty when missing. */
    getCustom(filename: string): string;
    /** Delete a custom file and its catalog row. */
    removeCustom(filename: string): boolean;
}

/** Structured logging unit returned by `app.logs()`. */
interface MbLogs {
    info(message: string): void;
    warn(message: string): void;
    error(message: string): void;
    /** Same severity as `error`. */
    critical(message: string): void;
    debug(message: string): void;
    trace(message: string): void;
}

/** Realtime unit returned by `app.rt()`. */
interface MbRealtime {
    /** Wake the realtime worker to drain change events immediately. */
    notifyChange(): void;
    /** Install database change hooks for `entityName`. */
    addDbHooks(entityName: string): void;
    /** Remove database change hooks for `entityName`. */
    dropDbHooks(entityName: string): void;
    /** Create an in-memory channel. Uses the current route auth when called from a handler. */
    createChannel(body: { name: string; publish?: string; subscribe?: string }): object;
    /** Publish `payload` to a channel. */
    publishChannel(name: string, payload: any): object;
    /** Delete a channel owned by the current caller. */
    deleteChannel(name: string): object;
}

/** C++ middleware factories. Each returns a `(req, res) => boolean` function. */
interface MbMiddlewares {
    getAuthToken(): MbMiddleware;
    hydrateContextData(): MbMiddleware;
    resolveSchema(): MbMiddleware;
    resolveAuthEntity(): MbMiddleware;
    resolveEntity(): MbMiddleware;
    hasAccess(entity: string): MbMiddleware;
    requireEntityAuth(entity: string): MbMiddleware;
    requireAdminOrEntityAuth(entity: string): MbMiddleware;
    requireAdminAuth(): MbMiddleware;
    requireGuestOnly(): MbMiddleware;
    hasEntityAccess(): MbMiddleware;
    requireExprEval(expr: string): MbMiddleware;
    settingsFeatureGate(key: string): MbMiddleware;
    rejectViewMutations(): MbMiddleware;
    /**
     * HTTP 503 when `strToBool` of `envVar` equals `blockWhenTruthy`.
     * Example: `envGate("MB_DISABLE_ADMIN_MUTATIONS", true)`.
     */
    envGate(envVar: string, blockWhenTruthy: boolean): MbMiddleware;
    /**
     * HTTP 429 after `maxRequests` in `windowSeconds`.
     * `byUser` defaults to `false` (limit by IP). `true` limits by user id, then IP.
     */
    rateLimit(maxRequests: number, windowSeconds: number, byUser?: boolean): MbMiddleware;
}

/** Utility functions. */
interface MbUtils {
    /** Time-based unique id. */
    generateTimeBasedId(): string;
    /** Readable time-based id. */
    generateReadableTimeId(): string;
    /** Short random id of `charCount` characters (default 16). */
    generateShortId(charCount?: number): string;
    /** Environment variable `key`, or `defaultValue` when unset. */
    getEnvOrDefault(key: string, defaultValue: string): string;
    /** Strip unsafe characters from `fileName`. */
    sanitizeFilename(fileName: string): string;
    /** Hash `password` for storage. */
    hashPassword(password: string): string;
    /** `true` when `password` matches `storedHash`. */
    verifyPassword(password: string, storedHash: string): boolean;
    /** `true` when `extension` is on the upload allow-list. */
    isAllowedFileExtension(extension: string): boolean;
    /** Safe `Content-Type` for `extension`. */
    safeContentType(extension: string): string;
    /** `true` for `true`, `1`, `on`, and `yes`. */
    strToBool(value: string): boolean;
    /** Encode an entity name as a Sqids schema id. */
    encodeNameSqid(name: string): string;
    /** Decode a Sqids schema id, or `null` when the value is not a name id. */
    decodeNameSqid(encoded: string): string | null;
}

/** Options for `MbHttp.fetch` and the method helpers. */
interface MbHttpOptions {
    /** Used by `fetch`. The method helpers set this themselves. */
    method?: string;
    /** Request headers. */
    headers?: Record<string, string>;
    /** Query parameters appended to the URL. */
    query?: Record<string, string | number | boolean>;
    /** JSON body. Sets `Content-Type: application/json` unless `headers` already has one. */
    json?: any;
    /** Form body encoded as `application/x-www-form-urlencoded`. */
    form?: Record<string, string | number | boolean>;
    /** Raw request body. */
    body?: string;
    /** Milliseconds to wait. Default `30000`. `0` waits without a limit. Maximum `600000`. */
    timeout?: number;
    /** Redirects to follow, from 0 to 10. Default `5`. */
    redirects?: number;
    /** Skip TLS certificate checks when `true`. */
    insecure?: boolean;
}

/** Completed HTTP call returned by `requests`. */
interface MbHttpResponse {
    /** `true` when `status` is 2xx and `error` is empty. */
    ok: boolean;
    /** HTTP status, or `0` when the request did not complete. */
    status: number;
    /** Short reason such as `OK`. */
    statusText: string;
    /** Final URL after redirects. */
    url: string;
    /** Response headers with lowercase names. */
    headers: Record<string, string>;
    /** Response text, or base64 when `encoding` is `"base64"`. Omitted by `download`. */
    body?: string;
    /** Set to `"base64"` when `body` is not UTF-8 text. */
    encoding?: string;
    /** Body size in bytes. */
    bytes: number;
    /** Empty on success. */
    error: string;
    /** File written by `download`. */
    path?: string;
    /** File bytes read by `upload`. */
    sent?: number;
}

/** Options for `MbHttp.upload`. */
interface MbHttpUploadOptions extends MbHttpOptions {
    /** Multipart field name. Default `"file"`. */
    field?: string;
    /** File name sent to the server. Defaults to the path's file name. */
    filename?: string;
    /** Content type of the file part. Default `application/octet-stream`. */
    contentType?: string;
    /** Extra multipart fields. */
    fields?: Record<string, string | number | boolean>;
}

/** One frame from `MbWebSocket.receive`. */
interface MbWebSocketMessage {
    /** `text`, `binary`, `ping`, `pong`, or `close`. */
    type: string;
    /** Frame payload. Base64 when `encoding` is `"base64"`. */
    data: string;
    /** Set to `"base64"` for binary frames. */
    encoding?: string;
}

/** WebSocket returned by `MbHttp.webSocket`. */
interface MbWebSocket {
    /** `true` after the handshake and before `close`. */
    connected(): boolean;
    /** Empty after a successful handshake. */
    error(): string;
    /** Send a text frame. Returns `false` when the socket is not open. */
    send(data: string): boolean;
    /** Send a JSON text frame. */
    sendJson(value: any): boolean;
    /**
     * Next queued frame, or `null` on timeout. `timeoutMs` defaults to `30000`.
     * Blocks the calling script while other scripts can run. Frames are not delivered through a callback.
     */
    receive(timeoutMs?: number): MbWebSocketMessage | null;
    /** Close the socket. */
    close(): void;
}

/** One Server-Sent Event from `MbEventSource.next`. */
interface MbSseEvent {
    /** Event name. `"message"` when the server omits one. */
    event?: string;
    /** Event data, without the trailing blank line. */
    data?: string;
    /** Last event id. */
    id?: string;
    /** `true` when the stream has ended. */
    closed?: boolean;
    /** Set when the stream failed. */
    error?: string;
}

/** Server-Sent Events stream returned by `MbHttp.eventSource`. */
interface MbEventSource {
    /** Empty while the stream is usable. */
    error(): string;
    /**
     * Next queued event, or `null` on timeout. `timeoutMs` defaults to `30000`.
     * Returns `{ closed: true, error }` when the stream has ended.
     * Blocks the calling script while other scripts can run. Events are not delivered through a callback.
     */
    next(timeoutMs?: number): MbSseEvent | null;
    /** Close the stream. */
    close(): void;
}

/**
 * Outbound client available as the global `requests`.
 * Each call is independent and blocks the calling script until it finishes.
 * A transport failure returns `status` 0 and a non-empty `error`.
 * In route handlers, middlewares, and record hooks, other scripts run during
 * the wait, so a script route can request another script route.
 */
interface MbHttp {
    /** Send a request. `options.method` defaults to `GET`. */
    fetch(url: string, options?: MbHttpOptions): MbHttpResponse;
    /** `fetch` with method `GET`. */
    get(url: string, options?: MbHttpOptions): MbHttpResponse;
    /** `fetch` with method `POST`. */
    post(url: string, options?: MbHttpOptions): MbHttpResponse;
    /** `fetch` with method `PUT`. */
    put(url: string, options?: MbHttpOptions): MbHttpResponse;
    /** `fetch` with method `PATCH`. */
    patch(url: string, options?: MbHttpOptions): MbHttpResponse;
    /** `fetch` with method `DELETE`. */
    delete(url: string, options?: MbHttpOptions): MbHttpResponse;
    /** Same as `delete`, for call sites that avoid the `delete` keyword. */
    del(url: string, options?: MbHttpOptions): MbHttpResponse;
    /** Write the response body to `path`. */
    download(url: string, path: string, options?: MbHttpOptions): MbHttpResponse;
    /** Send `path` as multipart form data. */
    upload(url: string, path: string, options?: MbHttpUploadOptions): MbHttpResponse;
    /**
     * Open a WebSocket. `http` is treated as `ws`, and `https` as `wss`.
     * `options.timeout` is the handshake timeout in milliseconds.
     */
    webSocket(url: string, options?: MbHttpOptions): MbWebSocket;
    /**
     * Open a Server-Sent Events stream.
     * `options.timeout` is the time to wait for response headers, in milliseconds.
     */
    eventSource(url: string, options?: MbHttpOptions): MbEventSource;
}

/** Handle for a script started with `workers.run`. */
interface MbWorker {
    /** `true` while the worker thread is still executing. */
    running(): boolean;
    /** Empty when the script finished cleanly, otherwise the error text. */
    error(): string;
    /** Absolute path of the worker script. */
    path(): string;
    /** Ask the worker to stop. The script must check `workers.stopping()`. */
    stop(): void;
    /**
     * Wait until the worker finishes.
     * With `timeoutMs`, returns `false` if the worker is still running.
     */
    join(timeoutMs?: number): boolean;
}

/** Background script workers. Each worker has its own heap and thread. */
interface MbWorkers {
    /**
     * Run a script file from the scripts directory on a new thread.
     * Throws `Cannot find script` when the file is missing or the path leaves the scripts directory.
     */
    run(path: string): MbWorker;
    /**
     * `true` on a worker thread after `stop()` or server shutdown.
     * Always `false` on the main script.
     */
    stopping(): boolean;
}

/** Console output (goes to the server stdout). */
interface MbConsole {
    /** Alias of `info`. Writes an `[INFO]` line. */
    log(...args: any[]): void;
    /** Writes an `[INFO]` line. */
    info(...args: any[]): void;
    /** Writes a `[TRACE]` line. */
    trace(...args: any[]): void;
}

/**
 * Load a CommonJS module from the scripts directory or `scripts/node_modules`.
 * Relative ids resolve from the current module. Throws when the module cannot be found
 * or the resolved path is outside the scripts directory.
 */
declare function require(id: string): any;

/**
 * CommonJS locals, defined only inside a file loaded by `require`.
 * `main.mb.js` is a global script and does not define these.
 */
declare var module: { id: string; filename: string; loaded: boolean; exports: any } | undefined;
declare var exports: any;
declare var __filename: string | undefined;
declare var __dirname: string | undefined;

declare const app: MantisBaseApp;
declare const requests: MbHttp;
declare const workers: MbWorkers;
declare const middlewares: MbMiddlewares;
declare const utils: MbUtils;
declare const console: MbConsole;

/**
 * Optional lifecycle hooks — define any of these in your script:
 * - `onServerStart()`: runs after scripts load, before listening.
 * - `onServerShutdown()`: runs before scripting engine is destroyed.
 * - `onRecordCreated(entity, recordId)` / `onRecordUpdated(entity, recordId)`:
 *   queued after the write commits and run in order in the background.
 *   The write does not wait for them, and a hook error does not undo it.
 */
declare var onServerStart: (() => void) | undefined;
declare var onServerShutdown: (() => void) | undefined;
declare var onRecordCreated: ((entity: string, recordId: string) => void) | undefined;
declare var onRecordUpdated: ((entity: string, recordId: string) => void) | undefined;
