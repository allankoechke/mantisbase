# HTTP SDK examples

Call a running MantisBase server from the official HTTP SDKs.

**Prerequisites:** `./mantisbase serve` (or Docker). For entity list, apply [01-blog](../01-blog/) first.

Install one client:

```bash
npm install mantisbase-sdk
pip install mantisbase-sdk
go get github.com/koaleygroup/mantisbase-sdk-go
```

C++ consumption is in the [mantisbase-sdk-cpp](https://github.com/koaleygroup/mantisbase-sdk-cpp) README.

## Health

```bash
curl http://localhost:7070/api/v1/health
```

```js
import { MantisBase } from "mantisbase-sdk";
const mb = new MantisBase("http://localhost:7070");
console.log(await mb.health());
```

```python
from mantisbase_sdk import MantisBase
mb = MantisBase("http://localhost:7070")
print(mb.health())
```

```go
c := mb.New("http://localhost:7070")
h, _ := c.Health(context.Background())
fmt.Println(h["status"])
```

```cpp
mantisbase::sdk::Client client("http://localhost:7070");
auto health = client.health();
```

## Auth and CRUD

```js
await mb.admins.login("admin@example.com", "secret");
await mb.auth("users").login("user@example.com", "secret");
const page = await mb.entity("posts").list({ limit: 20, filter: { status: "published" } });
await mb.entity("posts").create({ title: "Hello", status: "published" });
```

```python
mb.admins.auth_with_password("admin@example.com", "secret")
mb.auth("users").login("user@example.com", "secret")
page = mb.entity("posts").get_list(limit=20, filter={"status": "published"})
mb.entity("posts").create({"title": "Hello", "status": "published"})
```

```go
_, _ = c.LoginAdmin(ctx, "admin@example.com", "secret")
_, _ = c.Login(ctx, "users", "user@example.com", "secret")
page, _ := c.List(ctx, "posts", mb.ListOptions{Limit: 20, Filter: map[string]any{"status": "published"}})
_, _ = c.Create(ctx, "posts", map[string]any{"title": "Hello", "status": "published"})
_ = page
```

```cpp
client.loginAdmin("admin@example.com", "secret");
client.login("users", "user@example.com", "secret");
mantisbase::sdk::ListOptions opts;
opts.limit = 20;
opts.filter = {{"status", "published"}};
auto page = client.list("posts", opts);
client.create("posts", {{"title", "Hello"}, {"status", "published"}});
```

## Files

```js
const form = new FormData();
form.set("title", "Hello");
form.set("image", file);
const created = await mb.entity("posts").create(form);
```

```python
created = mb.entity("posts").create(
    {"title": "Hello"},
    files={"image": ("hello.txt", b"hello", "text/plain")},
)
body = mb.files.get("posts", created["image"])
```

```go
created, _ := c.CreateMultipart(ctx, "posts", map[string]string{"title": "Hello"}, map[string][]byte{"image": []byte("hello")})
body, _ := c.GetFile(ctx, "posts", fmt.Sprint(created["image"]))
_ = body
```

```cpp
auto created = client.createMultipart("posts", {{"title", "Hello"}}, {{"image", {"hello.txt", "hello", "text/plain"}}});
auto body = client.getFile("posts", created["image"]);
```

## Settings

Admin token required.

```js
const settings = await mb.settings.get();
await mb.settings.update({ orgName: "Acme" });
await mb.settings.setValue("orgName", settings.orgName);
```

```python
settings = mb.settings.get()
mb.settings.update({"orgName": "Acme"})
mb.settings.set_value("orgName", settings.get("orgName") or "Acme")
```

```go
settings, _ := c.GetSettings(ctx)
_, _ = c.UpdateSettings(ctx, map[string]any{"orgName": "Acme"})
_, _ = c.SetSetting(ctx, "orgName", settings["orgName"])
```

```cpp
auto settings = client.getSettings();
client.updateSettings({{"orgName", "Acme"}});
client.setSetting("orgName", settings.value("orgName", "Acme"));
```

## Realtime and custom channels

```js
mb.entity("posts").subscribe("*", (e) => console.log(e));
mb.entity("posts").subscribeWs("*", (e) => console.log(e));
await mb.realtime.createChannel({ name: "room", subscribe: "public" });
mb.realtime.subscribe("ch:room", (e) => console.log(e));
await mb.realtime.publish("room", { text: "hello" });
```

```python
mb.entity("posts").subscribe("*", lambda e: print(e))
mb.entity("posts").subscribe_ws("*", lambda e: print(e))
mb.realtime.create_channel({"name": "room", "subscribe": "public"})
mb.realtime.subscribe("ch:room", lambda e: print(e))
mb.realtime.publish("room", {"text": "hello"})
```

```go
c.Subscribe("posts", func(event string, data any) { fmt.Println(event, data) })
_, _ = c.SubscribeWS("posts", func(data any) { fmt.Println(data) })
_, _ = c.CreateChannel(ctx, map[string]any{"name": "room", "subscribe": "public"})
c.Subscribe("ch:room", func(event string, data any) { fmt.Println(data) })
_, _ = c.PublishChannel(ctx, "room", map[string]any{"text": "hello"})
```

```cpp
client.subscribe("posts", [](const std::string& event, const nlohmann::json& data) {});
client.subscribeWs("posts", [](const nlohmann::json& data) {});
client.createChannel({{"name", "room"}, {"subscribe", "public"}});
client.subscribe("ch:room", [](const std::string&, const nlohmann::json& data) {});
client.publishChannel("room", {{"text", "hello"}});
```

## Custom script route

With [07-scripting](../07-scripting/) loaded:

```js
const body = await mb.send("GET", "/api/v1/custom/health");
// { status: "ok", source: "script" }  — not the REST envelope
```

```python
print(mb.send("GET", "/api/v1/custom/health", raw=True))
```

```go
var script map[string]any
_ = c.Send(ctx, "GET", "/api/v1/custom/health", nil, nil, &script, true)
```

```cpp
auto script = client.send("GET", "/api/v1/custom/health", nullptr, true);
```

Full client docs: [doc/sdk.md](../../doc/sdk.md).
