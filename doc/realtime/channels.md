---
title: User channels
description: Send messages between clients on named channels.
group: realtime
order: 210
label: User channels
---

A channel is a named stream, not a table. Create, publish, and delete do not insert into `mb_change_log` and do not fire entity triggers. Channel state lives in memory and is cleared on restart.

Channel names use `[A-Za-z0-9_-]` and the configured max length. Subscribe with topic `ch:<name>`. `publish` and `subscribe` accept `public`, `auth`, or `owner` (defaults: `auth`). Create requires authentication (**401** for guests). Exceeding a name, payload, channel, or subscriber cap returns **4xx** and does not allocate a new channel.

Admins can list every channel, delete any channel, and publish or subscribe to channels in `owner` mode.

Deleting a channel, or disconnecting the owner's last remaining SSE/WebSocket session, closes the channel and notifies current listeners.

**List (admin)**

<!-- tabs -->

**curl**

```bash
curl http://localhost:7070/api/v1/realtime/channels \
  -H "Authorization: Bearer $ADMIN_TOKEN"
```

**JavaScript**

```js
const channels = await mb.realtime.listChannels();
```

**Python**

```python
channels = mb.realtime.list_channels()
```

**Go**

```go
channels, err := c.ListChannels(ctx)
```

**C++**

```cpp
auto channels = mb.listChannels();
```

<!-- /tabs -->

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

<!-- tabs -->

**curl**

```bash
curl -X POST http://localhost:7070/api/v1/realtime/channels \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"name":"room","publish":"auth","subscribe":"public"}'
```

**JavaScript**

```js
const channel = await mb.realtime.createChannel({ name: "room", publish: "auth", subscribe: "public" });
```

**Python**

```python
channel = mb.realtime.create_channel({"name": "room", "publish": "auth", "subscribe": "public"})
```

**Go**

```go
channel, err := c.CreateChannel(ctx, map[string]any{"name": "room", "publish": "auth", "subscribe": "public"})
```

**C++**

```cpp
auto channel = mb.createChannel({{"name", "room"}, {"publish", "auth"}, {"subscribe", "public"}});
```

<!-- /tabs -->

**Subscribe and listen**

<!-- tabs -->

**curl**

```bash
curl -N "http://localhost:7070/api/v1/realtime?topics=ch:room"
```

**JavaScript**

```js
mb.realtime.subscribe("ch:room", (event) => console.log(event));
```

**Python**

```python
mb.realtime.subscribe("ch:room", lambda event: print(event))
```

**Go**

```go
c.Subscribe("ch:room", func(event string, data any) { fmt.Println(event, data) })
```

**C++**

```cpp
mb.subscribe("ch:room", [](const std::string& event, const nlohmann::json& data) { std::cout << data << std::endl; });
```

<!-- /tabs -->

**Publish**

<!-- tabs -->

**curl**

```bash
curl -X POST http://localhost:7070/api/v1/realtime/channels/room \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"data":{"text":"hello"}}'
```

**JavaScript**

```js
await mb.realtime.publish("room", { text: "hello" });
```

**Python**

```python
mb.realtime.publish("room", {"text": "hello"})
```

**Go**

```go
_, err := c.PublishChannel(ctx, "room", map[string]any{"text": "hello"})
```

**C++**

```cpp
mb.publishChannel("room", {{"text", "hello"}});
```

<!-- /tabs -->

SSE listeners receive `event: message`. WebSocket clients send:

```json
{ "type": "channel.create", "name": "room", "publish": "auth", "subscribe": "public" }
{ "type": "channel.publish", "topic": "ch:room", "data": { "text": "hello" } }
{ "type": "channel.delete", "topic": "ch:room" }
```
