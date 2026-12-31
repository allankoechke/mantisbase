---
title: Realtime
description: Receive live record changes over Server-Sent Events.
group: realtime
order: 190
label: Overview and SSE
---

SSE, WebSocket, and user channels.

MantisBase provides **realtime database change notifications** over **Server-Sent Events (SSE)** for both SQLite and PostgreSQL backends. Clients subscribe to topics (entity names and optionally specific row IDs) and receive live `insert`, `update`, and `delete` events as they occur.

Authenticated clients can also open **user channels**: named in-memory streams that fan out JSON payloads without writing `mb_change_log`. Subscribe with the topic `ch:<name>`.

Fan-out looks up subscribers by topic. Each event is serialized once per transport and queued on a per-connection outbound buffer. A slow client is disconnected when that buffer is full; other subscribers still receive the event.

On SQLite, entity triggers write a compact `mb_change_log` row: the record id and the changed column names. The worker loads the public row only when an SSE or WebSocket client is subscribed to that entity or record. Delete events still carry a null body. Consumed rows are pruned so the log cannot grow without bound. PostgreSQL continues to deliver the row through `LISTEN`/`NOTIFY`.

### Endpoints

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/api/v1/realtime` | Open an SSE connection (optional initial `topics`). Returns `client_id` in the `connected` event. Returns **503** when SSE is disabled or the session cap is reached. |
| POST | `/api/v1/realtime` | Set topics for an existing session. Returns granted topics and a `denied` list. |
| GET | `/api/v1/realtime/channels` | List all channels. Admin only. |
| POST | `/api/v1/realtime/channels` | Create an in-memory channel. Requires authentication. |
| POST | `/api/v1/realtime/channels/{name}` | Publish a JSON payload to current subscribers of `ch:{name}`. |
| DELETE | `/api/v1/realtime/channels/{name}` | Delete a channel. Owner or admin. Listeners receive a terminal `closed` event. |

### Authentication

Realtime connections accept optional credentials via `?token=` (overrides header) or `Authorization: Bearer <token>`. Invalid or expired tokens at connect time are treated as **guest**. MbAuth can be upgraded on subscribe (POST or WS `subscribe` message) but cannot be downgraded or switched to another user.

Session IDs use the prefixes `rt_sse_...` and `rt_ws_...`.

Connect-only sessions with no subscribed topics are closed after **60 seconds**. Authenticated sessions expire when the JWT/session is revoked or expires; idle subscribed sessions are closed after **10 minutes**.

### GET /api/v1/realtime — Open SSE connection

Establishes a long-lived SSE stream. Topics are optional on connect; use POST to subscribe after receiving `client_id`.

**Query parameters**

| Parameter | Type | Required | Description |
|-----------|------|----------|-------------|
| `topics` | string | No | Comma-separated list of topics. Each topic is an entity name (e.g. `posts`), `entity:row_id`, or a user channel `ch:<name>`. Granted topics are filtered by access rules; denied topics appear in the `connected` event when present. |
| `token` | string | No | JWT or API key. Overrides `Authorization` when both are set. |

**Example (connect only)**

```bash
curl -N "http://localhost:7070/api/v1/realtime"
```

**Example (connect with public topics)**

```bash
curl -N "http://localhost:7070/api/v1/realtime?topics=posts,users"
```

**Response**

- **Content-Type:** `text/event-stream`
- **Connection:** keep-alive

The stream sends events in SSE format. Each event has an `event` type and a `data` line (JSON).

### POST /api/v1/realtime — Subscribe / update session

Sets the topic list for an existing SSE session (replaces prior subscriptions). Pass optional auth to upgrade from guest.

**Request body (JSON)**

| Field | Type | Required | Description |
|-------|------|----------|-------------|
| `client_id` | string | Yes | Session ID from the `connected` event (`rt_sse_...`). |
| `topics` | array | Yes | Topics to subscribe to. Empty array clears subscriptions. |
| `token` | string | No | JWT or API key for auth upgrade (alternative to `Authorization` header). |

**Response (200)**

```json
{
  "client_id": "rt_sse_1769987962000_0abc1",
  "topics": ["posts"],
  "denied": [
    { "topic": "private_items", "reason": "forbidden", "status": 403 }
  ]
}
```

MbAuth downgrade or switching to another user returns **403**.

**Example**

```bash
curl -X POST http://localhost:7070/api/v1/realtime \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '{
    "client_id": "rt_sse_1769987962000_0abc1",
    "topics": ["posts", "comments"]
  }'
```

### SSE event types

| Event | Description |
|-------|-------------|
| `connected` | Sent once when the SSE connection is established. Contains `client_id`, `topics`, and `timestamp`. |
| `ping` | Keep-alive sent periodically (every ~30 s). Contains `timestamp`. |
| `change` | A database change (insert, update, or delete) for a subscribed topic. |
| `message` | A user-channel publish for a subscribed `ch:<name>` topic. |
| `closed` | Terminal channel event after delete or owner disconnect. |
| `error` | Session error (e.g. `token_expired`). Connection may close afterward. |

### Event data format

**connected**

```json
{
  "client_id": "rt_sse_1769987962000_0abc1",
  "topics": ["posts", "users"],
  "timestamp": 1769987962
}
```

**ping**

```json
{"timestamp": 1769988043}
```

**change**

| Field | Type | Description |
|-------|------|-------------|
| `action` | string | One of `insert`, `update`, `delete`. |
| `entity` | string | MbEntity (table) name. |
| `row_id` | string | ID of the affected row. |
| `topic` | string | Topic that matched (entity or `entity:row_id`). |
| `timestamp` | number | Unix timestamp of the change. |
| `data` | object \| null | For `insert` and `update`, the row payload; for `delete`, `null`. Password fields on auth entities are omitted. |

**Example change (insert)**

```json
{
  "action": "insert",
  "data": {
    "created": "2026-02-02T02:19:38",
    "id": "019c1b81-364b-7000-8120-b5416b2c42c2",
    "updated": "2026-02-02T02:19:38"
  },
  "entity": "test",
  "row_id": "019c1b81-364b-7000-8120-b5416b2c42c2",
  "timestamp": 1769988013,
  "topic": "test"
}
```

**Example change (delete)**

```json
{
  "action": "delete",
  "data": null,
  "entity": "test",
  "row_id": "019c1b81-1501-7000-9d65-1541c14f99b7",
  "timestamp": 1769988013,
  "topic": "test"
}
```

### Access control

Realtime endpoints use the same access rules as entity `list` and `get`:

- Subscribing to an entity (e.g. `posts`) requires **list** access on that entity.
- Subscribing to a specific row (e.g. `posts:&lt;id&gt;`) requires **get** access.

Rules that read `@record` are checked again for every change, so subscribers only receive changes to rows they can currently read. A row that moves to another owner stops being delivered to the previous one. With SQLite, delete events do not carry the deleted row, so only admins receive them on entities with such rules.

Invalid or unauthorized topics result in `400`, `401`, or `403` responses depending on whether the request is malformed, unauthenticated, or forbidden by access rules.

### Backend support

Realtime is supported for:

- **SQLite** — Change detection via polling.
- **PostgreSQL** — Change detection via `LISTEN`/`NOTIFY` and triggers.

---

## WebSocket Realtime API

In addition to SSE, MantisBase provides a **WebSocket endpoint** for realtime notifications. It uses the same topic model as SSE.

### Endpoint

```
WS /api/v1/realtime/ws
```

### Connection

Authentication is **optional** at connect. Supply a JWT or API key (`mb_sk_...`) via `?token=` (overrides header) or `Authorization: Bearer <token>`. Invalid tokens are treated as guest. You receive a `client_id` immediately and subscribe afterward.

```javascript
const ws = new WebSocket("ws://localhost:7070/api/v1/realtime/ws");

ws.onopen = () => {
  // guest connect; pass token in subscribe to upgrade auth
  ws.send(JSON.stringify({
    type: "subscribe",
    token: token,
    topics: ["posts", "users"]
  }));
};

ws.onmessage = (event) => {
  const msg = JSON.parse(event.data);
  console.log(msg);
};
```

### Welcome message

On connect, the server sends:

```json
{
  "type": "connected",
  "client_id": "rt_ws_1769987962000_0abc1",
  "topics": []
}
```

### Subscribing

Send `{ "type": "subscribe", "topics": [...] }`. Optional `token` upgrades auth (for browsers that cannot set headers after connect). `{ "type": "auth", "token": "..." }` is equivalent to a token-only upgrade.

Topics follow the same format as SSE — entity name or `entity:row_id`. Subscribing **replaces** the current topic set.

```json
{ "type": "subscribe", "topics": ["posts", "comments"], "token": "<jwt>" }
```

The `subscribed` acknowledgement lists granted topics and denied failures:

```json
{
  "type": "subscribed",
  "topics": ["posts"],
  "denied": [{ "topic": "private_items", "reason": "forbidden", "status": 403 }]
}
```

### Keeping a connection open

A subscribed WebSocket connection is closed with code 1000 and reason `idle_timeout` after **10 minutes** without activity. Any text message or WebSocket protocol ping frame from the client, and any event delivered to it, restarts that timer. Pong frames that answer the server's own pings do not.

To keep a quiet connection open, send a protocol ping or this message every few minutes:

```json
{ "type": "ping" }
```

The server replies with `{ "type": "pong" }`.

### Change events

MbDatabase changes are delivered in the same format as SSE `change` events:

```json
{
  "action": "insert",
  "entity": "posts",
  "row_id": "019c1b81-364b-7000-8120-b5416b2c42c2",
  "topic": "posts",
  "timestamp": 1769988013,
  "data": { "id": "019c1b81-364b-7000-8120-b5416b2c42c2", "created": "2026-02-02T02:19:38" }
}
```

WebSocket change events include `"type": "change"` plus the same fields as SSE. Channel messages use `"type": "channel.message"` and terminal events use `"type": "channel.closed"`.

WebSocket realtime can be disabled by setting the environment variable `MB_DISABLE_REALTIME_WS=1` (or `true`). SSE can be disabled with `MB_DISABLE_REALTIME_SSE=1`. When the WebSocket session cap is reached, the server sends an error JSON message and closes the socket with code 1008.

### User channels

A channel is a named stream, not a table. Create, publish, and delete do not insert into `mb_change_log` and do not fire entity triggers. Channel state lives in memory and is cleared on restart.

Channel names use `[A-Za-z0-9_-]` and the configured max length. Subscribe with topic `ch:<name>`. `publish` and `subscribe` accept `public`, `auth`, or `owner` (defaults: `auth`). Create requires authentication (**401** for guests). Exceeding a name, payload, channel, or subscriber cap returns **4xx** and does not allocate a new channel.

Admins can list every channel, delete any channel, and publish or subscribe to channels in `owner` mode.

Deleting a channel, or disconnecting the owner's last remaining SSE/WebSocket session, closes the channel and notifies current listeners.

**List (admin)**

```bash
curl http://localhost:7070/api/v1/realtime/channels \
  -H "Authorization: Bearer $ADMIN_TOKEN"
```

```json
{
  "status": 200,
  "error": "",
  "data": [
    {
      "name": "room",
      "topic": "ch:room",
      "owner_entity": "users",
      "owner_id": "019c1b81-364b-7000-8120-b5416b2c42c2",
      "publish": "auth",
      "subscribe": "public",
      "subscribers": 3
    }
  ]
}
```

**Create**

```bash
curl -X POST http://localhost:7070/api/v1/realtime/channels \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"name":"room","publish":"auth","subscribe":"public"}'
```

**Subscribe and listen**

```bash
curl -N "http://localhost:7070/api/v1/realtime?topics=ch:room"
```

**Publish**

```bash
curl -X POST http://localhost:7070/api/v1/realtime/channels/room \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"data":{"text":"hello"}}'
```

SSE listeners receive `event: message`. WebSocket clients send:

```json
{ "type": "channel.create", "name": "room", "publish": "auth", "subscribe": "public" }
{ "type": "channel.publish", "topic": "ch:room", "data": { "text": "hello" } }
{ "type": "channel.delete", "topic": "ch:room" }
```

