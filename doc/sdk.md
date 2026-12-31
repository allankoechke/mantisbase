---
title: HTTP client SDKs
description: Call a MantisBase server from JavaScript, Python, Go, and C++.
group: sdk
order: 300
label: Overview
---

Hand-written HTTP clients for apps that talk to a running MantisBase server over `/api/v1/`. The machine-readable contract is [`openapi.yaml`](openapi.yaml).

HTTP SDKs call a running server. In-process bindings load the engine inside the same process. Keep the two apart:

| Package | Role |
|---------|------|
| `pip install mantisbase` | Embed the C++ engine in a Python process ([Python bindings](python.md)) |
| C++ `#include <mantisbase/mantisbase.h>` | Embed the engine in a C++ process ([Embedding](embedding.md)) |
| `mantisbase-sdk` (npm, PyPI, CMake) | HTTP client to a server |
| `github.com/koaleygroup/mantisbase-sdk-go` | HTTP client to a server |

## Repositories

| Language | Repository | Install |
|----------|------------|---------|
| JavaScript / TypeScript | [koaleygroup/mantisbase-sdk-js](https://github.com/koaleygroup/mantisbase-sdk-js) | `npm install mantisbase-sdk` |
| Python | [koaleygroup/mantisbase-sdk-python](https://github.com/koaleygroup/mantisbase-sdk-python) | `pip install mantisbase-sdk` |
| Go | [koaleygroup/mantisbase-sdk-go](https://github.com/koaleygroup/mantisbase-sdk-go) | `go get github.com/koaleygroup/mantisbase-sdk-go` |
| C++ | [koaleygroup/mantisbase-sdk-cpp](https://github.com/koaleygroup/mantisbase-sdk-cpp) | CMake FetchContent |

Package version tracks the MantisBase tag with the leading `v` removed. Pre-releases map as `v1.2.0-beta.1` → npm `1.2.0-beta.1`, PyPI `1.2.0b1`, Go `v1.2.0-beta.1`.

## Client surface

Default origin is `http://localhost:7070`. Requests go to `/api/v1/...`. JS is the reference client. Python uses snake_case. Go and C++ use exported methods on one client type.

### Transport

- Send JWTs or API keys (`mb_sk_...`) as `Authorization: Bearer <token>`. Realtime also accepts `?token=`.
- Typed service methods unwrap `{ "status", "data", "error" }`. Failures raise a typed error with HTTP status, envelope, and URL.
- `GET /health` is the documented exception (`{ "status": "OK" }`). See [Health Check](healthcheck.md).
- JavaScript `send()` always returns the raw body so custom script JSON is never force-unwrapped. Python, Go, and C++ `send` unwrap by default; pass `raw=True` / `raw=true` for custom routes.
- Browser clients send cookies (`credentials: "include"`) so the HttpOnly `mb_token` cookie from login still works.
- Tokens that expire within 30 seconds refresh automatically.

### Auth store

The client keeps the current token and auth record. Login, OTP login, OAuth completion, refresh, and admin login save the session. Logout clears it.

### Query, files, settings, realtime, auth

- List params: `limit`, `after`, `filter` (JSON object), `sort`, `fields`, `expand`. Default order is `id` ascending; `sort` always appends `id`. See [Query and batch](query.md).
- File fields use multipart on create/update. Batch routes accept JSON only. See [Files](files.md).
- Settings: admin `GET`/`PATCH /api/v1/sys/settings/config`, key helpers, and `POST /api/v1/sys/settings/smtp/test`. GET masks SMTP password as `"********"`. See [System API](sys.md).
- Realtime: SSE `GET /realtime` (`connected` / `ping` / `change`), POST topics with `client_id`, WebSocket `/realtime/ws`, user channels `ch:<name>`. See [Realtime](realtime.md).
- Entity auth, OTP, email verification, password reset, OAuth, API keys: [Authentication](auth.md). Admin login: [System API](sys.md).

These admin calls have the following names in each SDK:

| Call | JavaScript | Python | Go | C++ |
|------|------------|--------|----|-----|
| List one user's API keys | `auth(e).listApiKeys({ user_id })` | `auth(e).list_api_keys(user_id=...)` | `ListEntityAPIKeysForUser` | `listEntityApiKeys(e, userId)` |
| Check an access rule expression | `schemas.checkRule(expr, opts)` | `schemas.check_rule(expr, ...)` | `CheckRule` | `checkRule` |
| List realtime channels | `realtime.listChannels()` | `realtime.list_channels()` | `ListChannels` | `listChannels` |

## JavaScript

```js
import { MantisBase } from "mantisbase-sdk";

const mb = new MantisBase("http://localhost:7070");
await mb.admins.login("admin@example.com", "secret");
await mb.auth("users").login("user@example.com", "secret");
await mb.auth("users").refresh();

const page = await mb.entity("posts").list({
  limit: 20,
  filter: { status: "published" },
  expand: "author",
});

const form = new FormData();
form.set("title", "Hello");
form.set("image", file);
await mb.entity("posts").create(form);

const settings = await mb.settings.get();
await mb.settings.setValue("orgName", settings.orgName);

mb.entity("posts").subscribe("*", (e) => console.log(e));
mb.entity("posts").subscribeWs("*", (e) => console.log(e));
await mb.realtime.createChannel({ name: "room", subscribe: "public" });
mb.realtime.subscribe("ch:room", (e) => console.log(e));
await mb.realtime.publish("room", { text: "hello" });

const script = await mb.send("GET", "/api/v1/custom/health");
```

## Python

```python
from mantisbase_sdk import MantisBase

mb = MantisBase("http://localhost:7070")
mb.admins.auth_with_password("admin@example.com", "secret")
mb.auth("users").login("user@example.com", "secret")
mb.auth("users").refresh()

page = mb.entity("posts").get_list(limit=20, filter={"status": "published"}, expand="author")
created = mb.entity("posts").create(
    {"title": "Hello"},
    files={"image": ("hello.txt", b"hello", "text/plain")},
)
body = mb.files.get("posts", created["image"])

settings = mb.settings.get()
mb.settings.set_value("orgName", settings.get("orgName") or "Acme")

mb.entity("posts").subscribe("*", lambda e: print(e))
mb.entity("posts").subscribe_ws("*", lambda e: print(e))
mb.realtime.create_channel({"name": "room", "subscribe": "public"})
mb.realtime.subscribe("ch:room", lambda e: print(e))
mb.realtime.publish("room", {"text": "hello"})

print(mb.send("GET", "/api/v1/custom/health", raw=True))
```

## Go

```go
c := mb.New("http://localhost:7070")
ctx := context.Background()
_, _ = c.LoginAdmin(ctx, "admin@example.com", "secret")
_, _ = c.Login(ctx, "users", "user@example.com", "secret")
_, _ = c.Refresh(ctx, "users")

page, _ := c.List(ctx, "posts", mb.ListOptions{Limit: 20, Filter: map[string]any{"status": "published"}, Expand: "author"})
created, _ := c.CreateMultipart(ctx, "posts", map[string]string{"title": "Hello"}, map[string][]byte{"image": []byte("hello")})
_, _ = c.GetFile(ctx, "posts", fmt.Sprint(created["image"]))

settings, _ := c.GetSettings(ctx)
_, _ = c.SetSetting(ctx, "orgName", settings["orgName"])

c.Subscribe("posts", func(event string, data any) { fmt.Println(event, data) })
_, _ = c.SubscribeWS("posts", func(data any) { fmt.Println(data) })
_, _ = c.CreateChannel(ctx, map[string]any{"name": "room", "subscribe": "public"})
c.Subscribe("ch:room", func(event string, data any) { fmt.Println(data) })
_, _ = c.PublishChannel(ctx, "room", map[string]any{"text": "hello"})

var script map[string]any
_ = c.Send(ctx, "GET", "/api/v1/custom/health", nil, nil, &script, true)
_ = page
```

## C++

```cpp
mantisbase::sdk::Client mb("http://localhost:7070");
mb.loginAdmin("admin@example.com", "secret");
mb.login("users", "user@example.com", "secret");
mb.refresh("users");

mantisbase::sdk::ListOptions opts;
opts.limit = 20;
opts.filter = {{"status", "published"}};
opts.expand = "author";
auto page = mb.list("posts", opts);

auto created = mb.createMultipart("posts", {{"title", "Hello"}}, {{"image", {"hello.txt", "hello", "text/plain"}}});
auto body = mb.getFile("posts", created["image"]);

auto settings = mb.getSettings();
mb.setSetting("orgName", settings.value("orgName", "Acme"));

mb.subscribe("posts", [](const std::string& event, const nlohmann::json& data) {});
mb.subscribeWs("posts", [](const nlohmann::json& data) {});
mb.createChannel({{"name", "room"}, {"subscribe", "public"}});
mb.subscribe("ch:room", [](const std::string&, const nlohmann::json& data) {});
mb.publishChannel("room", {{"text", "hello"}});

auto script = mb.send("GET", "/api/v1/custom/health", nullptr, true);
```

## HTTP stacks

| SDK | Client |
|-----|--------|
| JavaScript | `fetch`, `EventSource`, `WebSocket` |
| Python | stdlib `urllib.request` and RFC 6455 sockets |
| Go | `net/http` and RFC 6455 sockets |
| C++ | cpp-httplib (HTTP and WebSocket) |

## Tests

Each SDK repo runs unit tests against a mocked HTTP layer, then integration tests that download a MantisBase GitHub Release binary, start it in a clean run directory (including `scripts/main.mb.js`), and exercise CRUD, auth, files, settings, realtime, and custom script routes. `MB_TEST_BIN` can point at a local binary. `MB_TEST_VERSION` pins the release tag.
