---
title: Migrations
description: Keep schema changes in versioned JavaScript files.
group: scripting
order: 290
label: Migrations
---

CLI migrations are JavaScript files in the migrations directory. Each file calls `migrate(up, down?)` once. Use `function` callbacks; Duktape does not parse arrow functions.

```js
migrate(function (app) {
    app.schemas.create({
        name: "posts",
        type: "base",
        fields: [{ name: "title", type: "string", required: true }],
        rules: { list: { mode: "public" }, get: { mode: "public" }, add: { mode: "auth" }, update: { mode: "auth" }, delete: { mode: "auth" } }
    });
    app.db().query("UPDATE posts SET title = 'untitled' WHERE title = ''");
}, function (app) {
    app.schemas.drop("posts");
});
```

`app.schemas.create(schema)`, `app.schemas.update(name, patch)`, and `app.schemas.drop(name)` write entity tables, `mb_tables`, and API routes. `app.db().query` runs on the same transaction as the rest of that file. Pending files apply automatically on app start. `mantisbase migrate diff` writes the next file from the live schema. With `--automigrate`, or when debug/`--dev` is on, each schema change writes that file automatically. See [CLI migrate](../cmd.md#migrate).

`app.rt().createChannel({ name, publish, subscribe })` creates an in-memory channel. Inside a route, the bound request auth is the channel owner. `publishChannel(name, payload)` fans the payload out to subscribers. `deleteChannel(name)` removes a channel owned by the caller.
