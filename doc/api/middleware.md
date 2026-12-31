---
title: Middleware
description: Run checks before a request reaches its handler.
group: rest
order: 120
label: Middleware
---

Middlewares are functions that run before your route handler, allowing you to add authentication, authorization, and request processing logic.

## Default Middlewares

Every endpoint automatically has two middlewares applied globally:

1. **`getAuthToken()`** - Extracts JWT token from `Authorization` header and stores it in request context
2. **`hydrateContextData()`** - Validates token, fetches user data from database, and populates request context with user information

Additionally, entity endpoints automatically have:
3. **`hasAccess(entity_name)`** - Evaluates entity access rules to determine if the authenticated user can perform the requested operation. Called automatically by entity endpoints to confirm access rules before data query.

## Available Middlewares

You can use these middlewares when creating custom endpoints:

| Middleware | Description | Usage |
|------------|-------------|-------|
| `getAuthToken()` | Extract token from Authorization header | Applied globally to all routes |
| `hydrateContextData()` | Validate token and load user data | Applied globally to all routes |
| `hasAccess(entity_name)` | Check entity access rules | Applied automatically to entity endpoints |
| `requireAdminAuth()` | Require admin authentication | Blocks non-admin users |
| `requireExprEval(expr)` | Custom expression gate on a route | Evaluates an mbs expression with the `@auth` / `@req` context; **403** `"Access denied!"` when the expression is false (no upfront auth requirement) |
| `requireEntityAuth(entity_name)` | Require auth from a specific entity | **401** without valid credentials; **403** when authenticated as another entity |
| `requireAdminOrEntityAuth(entity_name)` | Require admin or entity auth | **401** without valid credentials; **403** when authenticated as neither admin nor the given entity |
| `requireGuestOnly()` | Require no authentication | Blocks authenticated users, only allows guests |
| `rateLimit(max_requests, window_seconds, use_user_id)` | Rate limiting middleware | Limits requests per time window by IP or user ID |
| `envGateMiddleware(env_var, block_when_truthy)` | Environment gate | Blocks with **503** when the env var is truthy (`true`, `1`, `on`, `yes`); otherwise the request continues |

### `envGateMiddleware`

Blocks route execution when an environment variable matches a configured truthy value. The env var is read on each request (not cached at startup).

```cpp
// Block admin account mutations when MB_DISABLE_ADMIN_MUTATIONS is set to true/1/on/yes
router.Post("/api/v1/sys/admins", handler, {
    requireAdminAuth(),
    envGateMiddleware("MB_DISABLE_ADMIN_MUTATIONS", true)
});
```

| Env value | Behavior |
|-----------|----------|
| Unset | Normal operation |
| `false`, `0`, or any other non-truthy string | Normal operation (ignored) |
| `true`, `1`, `on`, `yes`, `t` | **503** — `{"status":503,"error":"Resource action temporarily disabled","data":{}}` |

See [Docker environment variables](../docker.md#configuration) for production flags.

## Using Middlewares

When creating custom endpoints, you can specify middlewares as the third parameter:

```cpp
// Require admin authentication
router.Get("/api/v1/admin/stats", [](MbRequest& req, MbResponse& res) {
    res.sendJSON(200, {{"stats", "data"}});
}, {requireAdminAuth()});

// Require authentication from specific entity
router.Get("/api/v1/users/profile", [](MbRequest& req, MbResponse& res) {
    auto auth = req.get<json>("auth", json::object());
    std::string userId = auth["id"];
    // ... return user profile
}, {requireEntityAuth("users")});

// Allow admins OR users from specific entity
router.Get("/api/v1/posts/draft", [](MbRequest& req, MbResponse& res) {
    // ... return draft posts
}, {requireAdminOrEntityAuth("users")});

// Guest-only endpoint (no authentication required)
router.Get("/api/v1/public/info", [](MbRequest& req, MbResponse& res) {
    res.sendJSON(200, {{"info", "public data"}});
}, {requireGuestOnly()});

// Custom expression evaluation
router.Get("/api/v1/restricted", [](MbRequest& req, MbResponse& res) {
    // ... handler
}, {requireExprEval("@auth.id != null && @auth.user.email_verified == true")});

// Rate limiting by IP address (100 requests per minute)
router.Get("/api/v1/data", [](MbRequest& req, MbResponse& res) {
    res.sendJSON(200, {{"data", "response"}});
}, {rateLimit(100, 60, false)});

// Rate limiting by user ID (10 requests per second)
router.Post("/api/v1/upload", [](MbRequest& req, MbResponse& res) {
    // ... handler
}, {rateLimit(10, 1, true)});

// Multiple middlewares (executed in order)
router.Post("/api/v1/sensitive", [](MbRequest& req, MbResponse& res) {
    // ... handler
}, {
    requireAdminAuth(),
    requireExprEval("(@req.body.priority ?? 10) <= 5")
});
```

## Accessing User Data in Handlers

After middlewares run, you can access authenticated user data from the request context:

```cpp
router.Get("/api/v1/me", [](MbRequest& req, MbResponse& res) {
    // Get auth data from context (set by middlewares)
    auto auth = req.get<json>("auth", json::object());
    
    if (auth["type"] == "guest") {
        res.sendJSON(401, {{"error", "Not authenticated"}});
        return;
    }
    
    // Access user information
    std::string userId = auth["id"];
    std::string userEntity = auth["entity"];
    json userData = auth["user"]; // Full user record from database
    
    res.sendJSON(200, {{"user", userData}});
});
```

> **Note**: Middlewares execute in the order they are specified. If a middleware returns `HandlerResponse::Handled`, subsequent middlewares and the handler are skipped.
