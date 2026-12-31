---
title: WebSocket realtime
description: Receive live record changes over a WebSocket.
group: realtime
order: 200
label: WebSocket
---

In addition to SSE, MantisBase provides a **WebSocket endpoint** for realtime notifications. It uses the same topic model as SSE.

## Endpoint

```
WS /api/v1/realtime/ws
```

## Connection

Authentication is **optional** at connect. Supply a JWT or API key (`mb_sk_...`) via `?token=` (overrides header) or `Authorization: Bearer <token>`. Invalid tokens are treated as guest. You receive a `client_id` immediately and subscribe afterward.

<!-- tabs -->

**Browser API**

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

**JavaScript**

```js
mb.realtime.subscribeWs("posts", (event) => console.log(event));
mb.realtime.subscribeWs("users", (event) => console.log(event));
```

**Python**

```python
mb.realtime.subscribe_ws("posts", lambda event: print(event))
mb.realtime.subscribe_ws("users", lambda event: print(event))
```

**Go**

```go
_, err := c.SubscribeWS("posts", func(data any) { fmt.Println(data) })
_, err = c.SubscribeWS("users", func(data any) { fmt.Println(data) })
```

**C++**

```cpp
mb.subscribeWs("posts", [](const nlohmann::json& data) { std::cout << data << std::endl; });
mb.subscribeWs("users", [](const nlohmann::json& data) { std::cout << data << std::endl; });
```

<!-- /tabs -->

## Welcome message

On connect, the server sends:

```json
{
  "type": "connected",
  "client_id": "rt_ws_1769987962000_0abc1",
  "topics": []
}
```

## Subscribing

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

## Keeping a connection open

A subscribed WebSocket connection is closed with code 1000 and reason `idle_timeout` after **10 minutes** without activity. Any text message or WebSocket protocol ping frame from the client, and any event delivered to it, restarts that timer. Pong frames that answer the server's own pings do not.

To keep a quiet connection open, send a protocol ping or this message every few minutes:

```json
{ "type": "ping" }
```

The server replies with `{ "type": "pong" }`.

## Change events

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
