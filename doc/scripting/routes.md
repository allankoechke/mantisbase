---
title: Routes and middleware
description: Add HTTP routes and middleware in JavaScript.
group: scripting
order: 250
label: Routes and middleware
---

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
