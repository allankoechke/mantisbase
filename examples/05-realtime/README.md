# Realtime (SSE)

Subscribe to entity change events via Server-Sent Events.

## Apply schema

```bash
export BASE_URL=http://localhost:7070
export ADMIN_TOKEN=<your_admin_jwt>

curl -X POST "$BASE_URL/api/v1/schemas" \
  -H "Authorization: Bearer $ADMIN_TOKEN" \
  -H "Content-Type: application/json" \
  -d @schemas/messages.json
```

## Subscribe

Open an SSE connection (requires `curl` 7.86+ for `--no-buffer`):

```bash
curl -N "$BASE_URL/api/v1/realtime?topics=messages"
```

In another terminal, create a record:

```bash
curl -X POST "$BASE_URL/api/v1/entities/messages" \
  -H "Content-Type: application/json" \
  -d '{"title": "Hello realtime"}'
```

You should receive a `connected` event with `client_id`, then change events when records are created/updated/deleted.

## Expected behavior

| Scenario | Expected |
|----------|----------|
| Connect without topics | 200, empty topics array |
| Connect with `topics=messages` (public entity) | 200, `messages` in granted topics |
| Invalid topic name | 400 |
| MbAuth-only entity without token | Topic not granted |

See [`http/sse-subscribe.sh`](http/sse-subscribe.sh) for a minimal subscribe script.

## User channels

Channels are in-memory pub/sub streams. Publishing does not write a database row.

```bash
export USER_TOKEN=<jwt>
./http/channel-pubsub.sh
```

Or step by step:

```bash
curl -X POST "$BASE_URL/api/v1/realtime/channels" \
  -H "Authorization: Bearer $USER_TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"name":"room","publish":"auth","subscribe":"public"}'

curl -N "$BASE_URL/api/v1/realtime?topics=ch:room"
```

In another terminal:

```bash
curl -X POST "$BASE_URL/api/v1/realtime/channels/room" \
  -H "Authorization: Bearer $USER_TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"data":{"text":"hello"}}'
```

| Scenario | Expected |
|----------|----------|
| Guest create | 401 |
| Subscribe `ch:room` after create | `connected` includes `ch:room` when ACL allows |
| Publish `{ "data": { "text": "hello" } }` | SSE `event: message` with that payload |
| Second channel | Does not receive the first channel's messages |

## Next steps

- [Realtime API](../../doc/realtime.md) — SSE
- [WebSocket](../../doc/realtime/websocket.md) — `/api/v1/realtime/ws`
- [User channels](../../doc/realtime/channels.md)
