---
title: Query and batch
description: Filter, sort, page through, and expand records, and write many records at once.
group: concepts
order: 50
label: Query and batch
---

List pagination, filters, sort, field projection, expand, and batch CRUD.

## Query Parameters

MbEntity list endpoints use cursor-based pagination. The default order is record `id` ascending. `sort` always appends `id` as a tie-break so `after` stays stable.

| Parameter | Default | Description |
|-----------|---------|-------------|
| `limit` | `50` | Number of records to return (1–500) |
| `after` | — | Cursor (`id` of the last item from the previous page). Reuse the same `sort` and `filter` on the next page. |
| `filter` | — | URL-encoded JSON object of field filters. A scalar is equality, e.g. `{"status":"active"}`. An object may use `eq`, `ne`, `gt`, `gte`, `lt`, `lte`, `in`, `like`, and `null`. |
| `sort` | `id:asc` | Comma-separated `field` or `field:asc` / `field:desc` |
| `fields` | — | Comma-separated or JSON list of columns to return. `id` is always included. Also valid on `GET /api/v1/entities/<entity>/:id`. |
| `expand` | — | Comma-separated foreign-key field names to load related records (depth 1). Also valid on `GET /api/v1/entities/<entity>/:id`. |

**Example:**

```bash
# First page
curl "http://localhost:7070/api/v1/entities/posts?limit=20"

# Next page (using cursor from previous response)
curl "http://localhost:7070/api/v1/entities/posts?limit=20&after=<cursor>"

# Filtered list
curl "http://localhost:7070/api/v1/entities/posts?filter=%7B%22status%22%3A%22active%22%7D"

# Range and membership filters
curl "http://localhost:7070/api/v1/entities/posts?filter=%7B%22price%22%3A%7B%22gte%22%3A10%2C%22lt%22%3A20%7D%7D"
curl "http://localhost:7070/api/v1/entities/posts?filter=%7B%22status%22%3A%7B%22in%22%3A%5B%22active%22%2C%22draft%22%5D%7D%7D"

# Sort and project columns
curl "http://localhost:7070/api/v1/entities/posts?sort=created:desc&fields=id,title"

# Expand a foreign-key field on get or list
curl "http://localhost:7070/api/v1/entities/posts/<id>?expand=author"
curl "http://localhost:7070/api/v1/entities/posts?expand=author"
```

**Response:**

```json
{
  "status": 200,
  "data": {
    "items_count": 20,
    "limit": 20,
    "has_more": true,
    "cursor": "019c1b81-364b-7000-8120-b5416b2c42c2",
    "items": [...]
  },
  "error": ""
}
```

When `has_more` is `false`, you have reached the last page.

### Batch create, update, and delete

Batch routes use the same `add`, `update`, and `delete` access rules as the single-record endpoints. Custom rules are evaluated once per item, with that item as `@req.body` and, for updates and deletes, the stored row as `@record`. If any item fails a custom rule, the request returns **403** (**401** for guests) and writes nothing.

The body is a JSON array of at most 100 items. Create items are record objects. Update items are objects that include `id`. Delete items are id strings or `{ "id": "..." }` objects. `{ "records": [...] }` and `{ "ids": [...] }` wrappers are also accepted.

Successful batch calls return `{ items, ok, failed }`. Each item has its own `status`. The HTTP status is **201** or **200** when every item succeeds, **207** when some items fail after validation, and **400** when the body is invalid. File fields are not accepted; use the single-record multipart endpoints.

```bash
curl -X PATCH http://localhost:7070/api/v1/batch/entities/posts \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '[{"id": "<id>", "title": "Updated"}]'

curl -X DELETE http://localhost:7070/api/v1/batch/entities/posts \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '["<id>"]'
```

### Sort, filter operators, and field projection

`sort=created:desc` orders by `created` descending, then `id` ascending. Pass the previous page `cursor` as `after` with the same `sort`.

Filter operators:

| Operator | Meaning |
|----------|---------|
| `eq` / scalar | Equal |
| `ne` | Not equal |
| `gt`, `gte`, `lt`, `lte` | Range comparison |
| `in` | Value is in a non-empty array (at most 100 entries) |
| `like` | SQL `LIKE` pattern, at most 128 characters |
| `null` | `true` for `IS NULL`, `false` for `IS NOT NULL`. A JSON `null` value is also `IS NULL`. |

Unknown fields or operators return **400**. `like` is limited to string and single-file fields. Range operators apply to string, int, double, date, and single-file fields.

View entities have no schema fields. `filter`, `sort`, and `fields` use the columns returned by the view. Column types come from the database. An unknown view column still returns **400**. `expand` stays unavailable because a view has no foreign-key fields.

Date filters accept `YYYY-MM-DD`, `YYYY-MM-DDTHH:MM`, `YYYY-MM-DDTHH:MM:SS`, a space instead of `T`, a trailing `Z`, or a numeric offset such as `+03:00`. Date-only values use `00:00:00`. Writes parse dates the same way, so filtering on the value you wrote finds that record. The canonical stored form is UTC `YYYY-MM-DD HH:MM:SS`.

`fields=id,title` returns only those columns. `id` is always included. Without `expand`, the list and get queries select those columns instead of every column. Password and hidden fields stay omitted even when named. Unknown field names return **400**.

### Expand foreign keys

`expand` names foreign-key fields on the requested entity. A successful expand replaces the stored id with the related record. Expansion is depth 1: related records keep their own foreign-key ids.

Each expand field is loaded with one `WHERE <referenced field> IN (...)` query for the current page (at most 500 unique related keys per field). Related rows omit password and hidden fields; `secret` values stay masked.

The related entity's access rules still apply. A single-record GET uses the related `get` rule. A list uses the related `list` and `get` rules. Rules that read `@record` are checked against each related row. If the caller cannot read the related row, the response keeps the original id and does not include the related fields.

Unknown expand names, names that are not foreign keys, and empty tokens return **400**.

---
