---
name: mantisbase-realtime-files
description: >-
  MantisBase SSE realtime subscriptions, WebSocket, and file upload fields.
  Use when building live dashboards or document/attachment features.
---

# MantisBase Realtime & Files

## Server-Sent Events (SSE)

Connect:
```
GET /api/v1/realtime?topics=messages,posts
```

- First event: `event: connected` with `client_id` and granted `topics`.
- Subsequent events on record create/update/delete.
- Public entities grant topics to guests; auth-only entities require Bearer token.

Example: [`examples/05-realtime/`](../../examples/05-realtime/).

```bash
curl -N "http://localhost:7070/api/v1/realtime?topics=messages"
```

WebSocket alternative: `/api/v1/realtime/ws` (see API docs).

## User channels

Channels are in-memory streams. Subscribe with topic `ch:<name>`.

```bash
curl -X POST "$BASE_URL/api/v1/realtime/channels" \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"name":"room","publish":"auth","subscribe":"public"}'

curl -N "$BASE_URL/api/v1/realtime?topics=ch:room"

curl -X POST "$BASE_URL/api/v1/realtime/channels/room" \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"data":{"text":"hello"}}'
```

- Create requires authentication.
- `publish` / `subscribe`: `public`, `auth`, or `owner`.
- Restart clears channels. Delete or last owner disconnect closes the channel.

## File fields

Schema field type: `file`. One file by default; set `"multiple": true` for several files on the same field. Optional keys: `maxSelect`, `mimeTypes`, `maxSize`, `protected`.

```json
{"name": "attachment", "type": "file"}
{"name": "gallery", "type": "file", "multiple": true, "maxSelect": 5}
{"name": "secret", "type": "file", "protected": true}
```

Upload via multipart:
```bash
curl -X POST http://localhost:7070/api/v1/entities/documents \
  -H "Authorization: Bearer $TOKEN" \
  -F "title=Report" \
  -F "attachment=@./report.pdf"
```

Serve files:
```
GET /api/v1/files/{entity}/{filename}
```

PATCH `gallery+` / `gallery-` to append or remove stored names. Omitting the field keeps existing files. Override one file's rules with `PATCH /api/v1/files/{entity}/{filename}`. Authenticated custom uploads use `POST /api/v1/files` and `GET /api/v1/files/@scripts/{filename}`.

Example: [`examples/06-files/`](../../examples/06-files/).

## Notes

- Filenames are sanitized and prefixed to prevent collisions.
- PATCH with `"multiple": true`: omit the field to keep files; use `field+` / `field-`, or send `[]` to clear.
- Content that does not match the extension is **415**. Over `maxSelect` is **400**.
- Protected files require auth. Disable uploads in production if unused: `MB_DISABLE_FILE_UPLOADS=1`.

## Docs

- [Realtime](../../doc/realtime.md)
- [WebSocket](../../doc/realtime/websocket.md)
- [User channels](../../doc/realtime/channels.md)
- [File Handling](../../doc/files.md)
