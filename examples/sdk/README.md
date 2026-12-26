# HTTP SDK examples

Call a running MantisBase server from the official HTTP SDKs. These snippets match `GET /api/v1/health` and `GET /api/v1/entities/posts`.

**Prerequisites:** `./mantisbase serve` (or Docker). For entity list, apply [01-blog](../01-blog/) first.

Install one client:

```bash
npm install mantisbase-sdk
pip install mantisbase-sdk
go get github.com/koaleygroup/mantisbase-sdk-go
```

C++ consumption is in the [mantisbase-sdk-cpp](https://github.com/koaleygroup/mantisbase-sdk-cpp) README.

## Health

curl:

```bash
curl http://localhost:7070/api/v1/health
```

JavaScript:

```js
import { MantisBase } from "mantisbase-sdk";

const mb = new MantisBase("http://localhost:7070");
console.log(await mb.health());
```

Python:

```python
from mantisbase_sdk import MantisBase

mb = MantisBase("http://localhost:7070")
print(mb.health())
```

## List posts

curl:

```bash
curl "http://localhost:7070/api/v1/entities/posts?limit=20"
```

JavaScript:

```js
const page = await mb.entity("posts").list({ limit: 20 });
console.log(page.items);
```

Python:

```python
page = mb.entity("posts").get_list(limit=20)
print(page["items"])
```

## Custom script route

With [07-scripting](../07-scripting/) loaded:

```js
const body = await mb.send("GET", "/api/v1/custom/health");
// { status: "ok", source: "script" }  — not the REST envelope
```

Full client docs: [doc/sdk.md](../../doc/sdk.md).
