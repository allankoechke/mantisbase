@page docs_sdk HTTP Client SDKs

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
| C++ | [koaleygroup/mantisbase-sdk-cpp](https://github.com/koaleygroup/mantisbase-sdk-cpp) | CMake `find_package(mantisbase-sdk)` or FetchContent |

Package version tracks the MantisBase tag with the leading `v` removed. Pre-releases map as `v1.2.0-beta.1` → npm `1.2.0-beta.1`, PyPI `1.2.0b1`, Go `v1.2.0-beta.1`.

## Client surface

Default origin is `http://localhost:7070`. Requests go to `/api/v1/...`.

```js
const mb = new MantisBase("http://localhost:7070");
await mb.auth("users").login("user@example.com", "secret");
const page = await mb.entity("posts").list({
  limit: 20,
  filter: { status: "published" },
  expand: "author",
});
mb.entity("posts").subscribe("*", (e) => console.log(e.action, e.record));
```

Python uses snake_case (`auth_with_password`, `get_list`). Go uses `New` / `Entity`. C++ uses `MantisBase` with the same service split.

### Transport

- Send JWTs or API keys (`mb_sk_...`) as `Authorization: Bearer <token>`.
- Most JSON endpoints return `{ "status", "data", "error" }`. SDKs unwrap success and return `data`. Failures raise a typed error with HTTP status, envelope, and URL.
- `GET /health` is the documented exception (`{ "status": "OK" }`). See [Health Check](healthcheck.md).
- Browser clients send cookies (`credentials: "include"`) so the HttpOnly `mb_token` cookie from login still works.
- Custom JavaScript routes (`scripts/main.mb.js`) often return raw JSON from `res.json(...)`. Call them with `send(method, path, body)`. Do not assume the envelope on those paths.

### Auth store

The client keeps the current token and auth record. Login, OTP login, OAuth completion, refresh, and admin login save the session. Logout clears it.

### Query, files, realtime, auth

- List params: `limit`, `after`, `filter` (JSON object), `sort`, `fields`, `expand`. Default order is `id` ascending; `sort` always appends `id`. See [Query and batch](query.md).
- File fields use multipart on create/update. Batch routes accept JSON only. See [Files](files.md).
- Realtime: SSE `GET /realtime` (`connected` / `ping` / `change`), POST topics with `client_id`, WebSocket `/realtime/ws`, user channels `ch:<name>`. See [Realtime](realtime.md).
- Entity auth, OTP, email verification, password reset, OAuth, API keys: [Authentication](auth.md). Admin login: [System API](sys.md).

## HTTP stacks

| SDK | Client |
|-----|--------|
| JavaScript | `fetch`, `EventSource`, `WebSocket` |
| Python | stdlib `urllib.request` / `http.client` |
| Go | `net/http` |
| C++ | cpp-httplib |

## Tests

Each SDK repo runs unit tests against a mocked HTTP layer, then integration tests that download a MantisBase GitHub Release binary, start it in a clean run directory (including `scripts/main.mb.js`), and exercise CRUD, auth, files, realtime, and custom script routes.
