---
title: Quick start
description: Start MantisBase, create your first entity, and call its API.
group: start
order: 10
label: Quick start
---

<p align="center">
  <img src="../assets/mantisbase-banner-slim.png" alt="MantisBase" width="100%" />
</p>

A self-hosted C++20 BaaS — one binary, instant REST APIs, auth, realtime, and an admin dashboard.

<p align="center">
  <img src="../assets/mantisbase-banner.png" alt="MantisBase admin dashboard" width="100%" />
</p>

## Installation

### Pre-built Binary

1. Download the latest release from [GitHub Releases](https://github.com/allankoechke/mantisbase/releases)
2. Extract and run:

```bash
./mantisbase serve
```

The server starts on `http://localhost:7070`.

**Linux dependencies:**
```bash
sudo apt-get install -y libpq-dev uuid-dev
```

**macOS dependencies:**
```bash
brew install libpq ossp-uuid
```

### Build from Source

```bash
git clone --recurse-submodules https://github.com/allankoechke/mantisbase.git
cd mantisbase
cmake -B build
cmake --build build
./build/bin/mantisbase serve
```

See [Installation Guide](installation.md) for more details.

---

## First Steps

### 1. Create an Admin Account

```bash
./mantisbase admins --add admin@example.com your_password
```

### 2. Access the Admin Dashboard

Open `http://localhost:7070/mb` and log in with your admin credentials.

The dashboard lets you create entities, manage records and schemas, configure access rules, upload files, and set SMTP credentials under Settings — all without writing API calls.

![MantisBase Admin Dashboard](../assets/mantisbase-admin.png)

### 3. Create Your First MbEntity

**Using the Admin Dashboard (recommended):** navigate to Schemas, click New, and fill in the name, fields, and access rules.

**Using the API:**

The SDK examples in these docs assume a client named `mb` (`c` in Go) that is already signed in. See [HTTP client SDKs](sdk.md) to set one up.

<!-- tabs -->

**curl**

```bash
curl -X POST http://localhost:7070/api/v1/schemas \
  -H "Authorization: Bearer <admin_token>" \
  -H "Content-Type: application/json" \
  -d '{
    "name": "posts",
    "type": "base",
    "fields": [
      {"name": "title", "type": "string", "required": true},
      {"name": "content", "type": "string"}
    ],
    "rules": {
      "list": {"mode": "public", "expr": ""},
      "get": {"mode": "public", "expr": ""},
      "add": {"mode": "auth", "expr": ""},
      "update": {"mode": "custom", "expr": "@auth.user.email_verified == true"},
      "delete": {"mode": "", "expr": ""}
    }
  }'
```

**JavaScript**

```js
const schema = await mb.schemas.create({
    name: "posts",
    type: "base",
    fields: [
      {name: "title", type: "string", required: true},
      {name: "content", type: "string"}
    ],
    rules: {
      list: {mode: "public", expr: ""},
      get: {mode: "public", expr: ""},
      add: {mode: "auth", expr: ""},
      update: {mode: "custom", expr: "@auth.user.email_verified == true"},
      delete: {mode: "", expr: ""}
    }
  });
```

**Python**

```python
schema = mb.schemas.create({
    "name": "posts",
    "type": "base",
    "fields": [
      {"name": "title", "type": "string", "required": True},
      {"name": "content", "type": "string"}
    ],
    "rules": {
      "list": {"mode": "public", "expr": ""},
      "get": {"mode": "public", "expr": ""},
      "add": {"mode": "auth", "expr": ""},
      "update": {"mode": "custom", "expr": "@auth.user.email_verified == true"},
      "delete": {"mode": "", "expr": ""}
    }
  })
```

**Go**

```go
schema, err := c.CreateSchema(ctx, json.RawMessage(`{
    "name": "posts",
    "type": "base",
    "fields": [
      {"name": "title", "type": "string", "required": true},
      {"name": "content", "type": "string"}
    ],
    "rules": {
      "list": {"mode": "public", "expr": ""},
      "get": {"mode": "public", "expr": ""},
      "add": {"mode": "auth", "expr": ""},
      "update": {"mode": "custom", "expr": "@auth.user.email_verified == true"},
      "delete": {"mode": "", "expr": ""}
    }
  }`))
```

**C++**

```cpp
auto schema = mb.createSchema(nlohmann::json::parse(R"({
    "name": "posts",
    "type": "base",
    "fields": [
      {"name": "title", "type": "string", "required": true},
      {"name": "content", "type": "string"}
    ],
    "rules": {
      "list": {"mode": "public", "expr": ""},
      "get": {"mode": "public", "expr": ""},
      "add": {"mode": "auth", "expr": ""},
      "update": {"mode": "custom", "expr": "@auth.user.email_verified == true"},
      "delete": {"mode": "", "expr": ""}
    }
  })"));
```

<!-- /tabs -->

### 4. Use Your Auto-generated API

<!-- tabs -->

**curl**

```bash
# List all posts
curl http://localhost:7070/api/v1/entities/posts

# Get a specific post
curl http://localhost:7070/api/v1/entities/posts/<id>

# Create a post (requires authentication)
curl -X POST http://localhost:7070/api/v1/entities/posts \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '{"title": "My First Post", "content": "Hello World!"}'

# Update a post
curl -X PATCH http://localhost:7070/api/v1/entities/posts/<id> \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '{"title": "Updated Title"}'

# Delete a post
curl -X DELETE http://localhost:7070/api/v1/entities/posts/<id> \
  -H "Authorization: Bearer <token>"
```

**JavaScript**

```js
// List all posts
const page = await mb.entity("posts").list();

// Get a specific post
let record = await mb.entity("posts").getOne("<id>");

// Create a post (requires authentication)
record = await mb.entity("posts").create({ title: "My First Post", content: "Hello World!" });

// Update a post
const updated = await mb.entity("posts").update("<id>", { title: "Updated Title" });

// Delete a post
await mb.entity("posts").delete("<id>");
```

**Python**

```python
# List all posts
page = mb.entity("posts").get_list()

# Get a specific post
record = mb.entity("posts").get_one("<id>")

# Create a post (requires authentication)
record = mb.entity("posts").create({"title": "My First Post", "content": "Hello World!"})

# Update a post
updated = mb.entity("posts").update("<id>", {"title": "Updated Title"})

# Delete a post
mb.entity("posts").delete("<id>")
```

**Go**

```go
// List all posts
page, err := c.List(ctx, "posts", mb.ListOptions{})

// Get a specific post
record, err := c.Get(ctx, "posts", "<id>")

// Create a post (requires authentication)
record, err = c.Create(ctx, "posts", map[string]any{"title": "My First Post", "content": "Hello World!"})

// Update a post
updated, err := c.Update(ctx, "posts", "<id>", map[string]any{"title": "Updated Title"})

// Delete a post
err = c.Delete(ctx, "posts", "<id>")
```

**C++**

```cpp
// List all posts
auto page = mb.list("posts");

// Get a specific post
auto record = mb.get("posts", "<id>");

// Create a post (requires authentication)
record = mb.create("posts", {{"title", "My First Post"}, {"content", "Hello World!"}});

// Update a post
auto updated = mb.update("posts", "<id>", {{"title", "Updated Title"}});

// Delete a post
mb.remove("posts", "<id>");
```

<!-- /tabs -->

---

## Authentication

<!-- tabs -->

**curl**

```bash
# Login
curl -X POST http://localhost:7070/api/v1/auth/users/login \
  -H "Content-Type: application/json" \
  -d '{"identity": "user@example.com", "password": "password"}'

# Use the returned token
curl -H "Authorization: Bearer <token>" \
  http://localhost:7070/api/v1/entities/posts

# Verify the token is still valid
curl http://localhost:7070/api/v1/auth/verify \
  -H "Authorization: Bearer <token>"
```

**JavaScript**

```js
// Login
const session = await mb.auth("users").login("user@example.com", "password");

// Use the returned token
const page = await mb.entity("posts").list();

// Verify the token is still valid
const claims = await mb.auth().verify();
```

**Python**

```python
# Login
session = mb.auth("users").login("user@example.com", "password")

# Use the returned token
page = mb.entity("posts").get_list()

# Verify the token is still valid
claims = mb.auth().verify()
```

**Go**

```go
// Login
session, err := c.Login(ctx, "users", "user@example.com", "password")

// Use the returned token
page, err := c.List(ctx, "posts", mb.ListOptions{})

// Verify the token is still valid
claims, err := c.Verify(ctx)
```

**C++**

```cpp
// Login
auto session = mb.login("users", "user@example.com", "password");

// Use the returned token
auto page = mb.list("posts");

// Verify the token is still valid
auto claims = mb.verify();
```

<!-- /tabs -->

See [Authentication API](auth.md) for verify, refresh, logout, API keys, and OAuth.

---

## Access Control

Each entity defines per-operation access rules:

| Mode | Description |
|------|-------------|
| `"public"` | Open to everyone |
| `"auth"` | Any authenticated user; optional `entity` filter restricts auth entity |
| `""` (empty) | Admin only |
| `"custom"` | mbs expression — e.g. `@auth.id == @req.body.author_id` |

See [Access Rules](rules.md) for details.

---

## File Uploads

<!-- tabs -->

**curl**

```bash
curl -X POST http://localhost:7070/api/v1/entities/posts \
  -H "Authorization: Bearer <token>" \
  -F "title=My Post" \
  -F "image=@photo.jpg"
```

**JavaScript**

```js
const form = new FormData();
form.set("title", "My Post");
form.set("image", file); // a File or Blob
const record = await mb.entity("posts").create(form);
```

**Python**

```python
record = mb.entity("posts").create({"title": "My Post"},
    files={"image": ("photo.jpg", open("photo.jpg", "rb").read(), "image/jpeg")})
```

**Go**

```go
image, _ := os.ReadFile("photo.jpg")
record, err := c.CreateMultipart(ctx, "posts",
    map[string]string{"title": "My Post"},
    map[string][]byte{"image": image})
```

**C++**

```cpp
auto record = mb.createMultipart("posts",
    {{"title", "My Post"}},
    {{"image", {"photo.jpg", bytes, "image/jpeg"}}});
```

<!-- /tabs -->

Serve files at `GET /api/v1/files/posts/<filename>`. See [File Handling](files.md).

---

## Configuration

```bash
# Custom port and host
mantisbase serve --port 8080 --host 0.0.0.0

# Development mode
mantisbase --dev serve

# PostgreSQL database
mantisbase --db postgresql \
  --db-url "dbname=mantis host=localhost user=postgres password=pass" \
  serve
```

Set `MB_JWT_SECRET` in production. See [CLI Reference](cmd.md) for all options.

---

## Next Steps

1. [API Reference](api.md) — REST index, with [schemas](schemas.md), [query](query.md), [realtime](realtime.md), and [system](sys.md) pages
2. [Authentication API](auth.md) — MbAuth endpoints, API keys, OAuth
3. [Access Rules](rules.md) — Permission system
4. [File Handling](files.md) — Upload, serve, and delete files
5. [Scripting Guide](scripting.md) — First-class JavaScript extensions and migrations
6. [Embedding Guide](embedding.md) — Use MantisBase as a C++ library
7. [Python Bindings](python.md) — Secondary embedding; Python can also load the JS scripts
8. [Docker Guide](docker.md) — Container deployment

---

## Documentation

- [Installation Guide](installation.md) — Detailed installation instructions
- [CLI Reference](cmd.md) — All command-line options
- [API Reference](api.md) — REST index
- [Schemas](schemas.md) — Schema CRUD and field types
- [Query and batch](query.md) — Filters, sort, expand, and batch writes
- [Realtime](realtime.md) — SSE, WebSocket, and user channels
- [System API](sys.md) — Health, metrics, backups, and settings
- [Authentication API](auth.md) — MbAuth endpoints and usage
- [Access Rules](rules.md) — Permission system guide
- [Embedding Guide](embedding.md) — Use as a C++ library
- [File Handling](files.md) — File upload and serving
- [Scripting Guide](scripting.md) — First-class JavaScript extensions and migrations
- [Python Bindings](python.md) — `pip install mantisbase`
- [Docker Guide](docker.md) — Running in containers
