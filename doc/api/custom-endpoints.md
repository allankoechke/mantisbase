---
title: Custom endpoints
description: Add your own routes, read request bodies, and redirect paths.
group: rest
order: 110
label: Custom endpoints
---

You can create custom API endpoints using the router:

```cpp
router.Get("/api/v1/custom", [](MbRequest& req, MbResponse& res) {
    res.sendJSON(200, {{"message", "Custom endpoint"}});
}, {requireAdminAuth()});
```

## Request bodies: JSON and file uploads

PUT/PATCH/POST handlers share the single `(req, res)` signature. Both JSON
and `multipart/form-data` bodies are read through `MbRequest` (parsed lazily,
once per request):

| Method | Behavior |
|---|---|
| `req.jsonBody()` | Unified parsed body. JSON requests return the parsed body and throw `MbException(400)` on malformed JSON; multipart requests return an empty object until `parseFormDataToEntity()` maps the fields. |
| `req.bodyAsJson()` | Non-throwing alternative returning a `{body, error}` pair. |
| `req.isMultipartFormData()` | `true` when the body is `multipart/form-data`. |
| `req.formData()` | Multipart parts (text and file fields: `name`, `content`, `filename`, `content_type`); empty for JSON bodies. |
| `req.filesMetadata()` | File metadata keyed by form field name, available after `parseFormDataToEntity()`. |
| `req.parseFormDataToEntity(entity)` | Map multipart fields onto an entity for create/update (no-op for JSON). |
| `req.writeFiles(entity_name)` / `req.undoWrittenFiles(entity_name)` | Persist uploaded files / roll them back on failure (no-ops for JSON). |

A custom endpoint accepting both JSON and file uploads:

```cpp
router.Post("/api/v1/documents", [](MbRequest& req, MbResponse& res) {
    try {
        const auto entity = req.mbApp().entity("documents");

        req.parseFormDataToEntity(entity); // no-op for JSON bodies
        const json &body = req.jsonBody(); // throws 400 on malformed JSON

        if (const auto err = MbValidators::validateRequestBody(entity, body);
            err.has_value()) {
            res.sendJSON(400, {
                {"error", err.value()},
                {"status", 400},
                {"data", json::object()}
            });
            return;
        }

        req.writeFiles("documents"); // no-op for JSON bodies
        auto record = entity.create(body);
        res.sendJSON(201, {
            {"error", ""},
            {"status", 201},
            {"data", record}
        });
    } catch (const MbException &e) {
        req.undoWrittenFiles("documents");
        res.sendJSON(e.code(), {
            {"error", e.what()},
            {"status", e.code()},
            {"data", json::object()}
        });
    }
});
```

Uploaded files are served at `GET /api/v1/files/<entity>/<filename>`. Per-file rules can be overridden with `PATCH /api/v1/files/<entity>/<filename>`. Authenticated custom files use `POST/GET /api/v1/files` and `/api/v1/files/@scripts/<filename>`.
See [File Handling](../files.md) for more details.

## Path redirects

Redirect one path to another without writing a handler. The default is a `302 Found` redirect for `GET` requests; pass an explicit 3xx status and method constraints to customize, or an empty constraint list to allow all methods:

```cpp
// GET /api/v1/legacy -> 302 to /api/v1/custom
router.redirect("/api/v1/legacy", "/api/v1/custom");

// Permanent redirect for several methods
router.redirect("/api/v1/old-upload", "/api/v1/custom", 301, {"GET", "POST"});
```

Check the [Embedding Guide](../embedding.md) for more details.
