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
