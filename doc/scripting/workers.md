---
title: Workers and HTTP client
description: Run background workers and call other services from JavaScript.
group: scripting
order: 280
label: Workers and HTTP client
---

## Workers

`workers.run(path)` runs a script file on a background thread and returns a handle. The path is resolved from the scripts directory. A missing file, or a path that leaves that directory, throws `Cannot find script '<path>'`.

Each worker gets its own heap, `require`, `requests`, `app`, `console`, and `utils`. It does not get `app.router()`, request objects, or response objects, so it cannot register routes. At most 32 workers can run at once.

The handle methods are:

| Method | Meaning |
|---|---|
| `running()` | `true` while the worker thread is still executing |
| `error()` | Empty when the script finished cleanly, otherwise the error text |
| `path()` | Absolute path of the script |
| `stop()` | Asks the worker to stop. The script must check `workers.stopping()` |
| `join()` | Waits until the worker finishes and returns `true` |
| `join(timeoutMs)` | Waits up to `timeoutMs` and returns `false` if the worker is still running |

`workers.stopping()` is `true` on a worker thread after `stop()` or server shutdown. On the main script it is `false`. A worker that loops must check `workers.stopping()` and return. The runtime cannot interrupt a tight JavaScript loop.

Before the app exits, MantisBase asks every worker to stop and joins every worker thread. `onServerShutdown()` runs after that join. A worker blocked in `requests` finishes that call, then sees the stop flag on the next `workers.stopping()` check.

```js
const worker = workers.run("jobs/sync.js");
worker.join();
if (worker.error())
    console.log(worker.error());
```

```js
// scripts/jobs/sync.js
while (!workers.stopping()) {
    const health = requests.get("http://127.0.0.1:" + app.port + "/api/v1/health");
    if (!health.ok)
        console.log(health.error);
}
```

## HTTP client

The global `requests` object is a blocking client with a `fetch`-shaped response. It is separate from `app.router()`, whose `get`, `post`, `put`, `patch`, and `delete` methods register routes. It does not expose the server's HTTP library.

Each call is independent. `requests.get(url, options)` builds one request from that URL and those options, then returns a new response object. Headers, cookies, and timeouts from one call are not reused by the next call. The shared piece is the network thread, not request state.

Calls block the calling script until the response completes or the timeout expires. Network I/O runs on a separate thread, so a script can request this same server's routes, including `/api/v1/health` and `/api/v1/realtime`. Inside a route handler, middleware, or record hook, other JavaScript runs during the wait, so the target can be another script route. See [Thread safety](../scripting.md#thread-safety) for the cases that keep the lock.

A transport failure, a bad URL, or a timeout does not throw. The response has `status` `0` and a non-empty `error`. HTTP error statuses such as `404` or `405` still complete: `ok` is `false`, `status` is the HTTP code, and `error` is empty.

`fetch(url, options)` and the `get`, `post`, `put`, `patch`, and `delete` helpers (`del` is the same as `delete`) return:

| Field | Meaning |
|---|---|
| `ok` | `true` when `status` is 2xx and `error` is empty |
| `status` | HTTP status, or `0` when the request did not complete |
| `statusText` | Short reason, such as `OK` |
| `url` | Final URL after redirects |
| `headers` | Response headers, names in lowercase |
| `body` | Response text. Binary bodies are base64 and `encoding` is `"base64"` |
| `bytes` | Body size in bytes |
| `error` | Empty on success, otherwise a transport or URL error |

`options` is an object:

- `method`: used by `fetch`. The helpers set this themselves.
- `headers`: object of strings.
- `query`: object appended to the query string.
- `json`: encoded as JSON and sent as `application/json`.
- `form`: object encoded as `application/x-www-form-urlencoded`.
- `body`: raw string.
- `timeout`: milliseconds. The default is 30 seconds. `0` waits without a limit. The maximum is 600000 (10 minutes). A negative value is treated as `0`.
- `redirects`: how many redirects to follow, from 0 to 10. The default is 5. `301`, `302`, and `303` continue as `GET`. `307` and `308` keep the method and body.
- `insecure`: `true` skips TLS certificate checks.

`json`, `form`, and `body` are alternatives. When more than one is set, `json` wins, then `form`, then `body`. A response body larger than 8 MB is rejected with an error. `download` allows up to 32 MB.

```js
const health = requests.get("http://127.0.0.1:" + app.port + "/api/v1/health");
const created = requests.post("https://example.com/api/v1/entities/notes", {
    headers: { Authorization: "Bearer " + token },
    json: { title: "Hello" },
    timeout: 5000
});
const note = JSON.parse(created.body);
```

`download(url, path, options)` writes the response body to `path` and returns the same object plus `path`, without copying the body into the script. Parent directories are created. The body is written when the transport succeeds, including for a non-2xx status. `upload(url, path, options)` sends `path` as `multipart/form-data`. The default method is `POST`. `field` defaults to `"file"`. `filename` and `contentType` override the file part. `fields` is an object of extra form fields. `sent` is the number of file bytes read. A missing file returns `error` and does not throw.

`webSocket(url, options)` accepts `ws`, `wss`, `http`, or `https`. `http` is opened as `ws`, and `https` as `wss`. The call blocks until the handshake finishes or `options.timeout` expires. The handshake default is 10 seconds. `connected()` is `true` after the handshake. `send(text)` and `sendJson(value)` write a text frame and return `false` when the socket is not open. `receive(timeoutMs)` returns `{ type, data }` or `null` on timeout. The default receive timeout is 30 seconds. `type` is `text`, `binary`, `ping`, `pong`, or `close`. Binary frames set `encoding` to `"base64"`. `close()` ends the socket. `error()` is empty after a successful handshake.

Incoming frames are queued on the network thread, up to 256 messages. The oldest frame is dropped when the queue is full. JavaScript has no `onmessage` callback. Call `receive` to take the next frame. While `receive` waits inside a route handler, middleware, or record hook, other JavaScript can run. Frames that arrive during the wait are returned by that call or by a later `receive`.

`eventSource(url, options)` reads a Server-Sent Events stream over `http` or `https`. The call blocks until response headers arrive or `options.timeout` expires. The header default is 10 seconds. `next(timeoutMs)` returns `{ event, data, id }` or `null` on timeout. The default `next` timeout is 30 seconds. `event` defaults to `"message"`. When the stream ends or fails, `next` returns `{ closed: true, error }`. `close()` ends the stream. `error()` is set when the connection fails. As with WebSocket, events are queued and delivered only when the script calls `next`.

```js
const ws = requests.webSocket("ws://127.0.0.1:" + app.port + "/api/v1/realtime/ws");
const welcome = ws.receive(5000);
ws.sendJson({ type: "subscribe", topics: ["notes"] });
ws.close();

const stream = requests.eventSource("http://127.0.0.1:" + app.port + "/api/v1/realtime");
const connected = stream.next(5000);
stream.close();
```
