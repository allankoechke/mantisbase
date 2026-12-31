---
title: Files
description: Upload, serve, update, and delete files attached to records.
group: files
order: 220
label: Upload and serve
---

MantisBase supports file uploads and management for database records. Files can be associated with records through `file` fields and are stored on disk with references in the database. Set `"multiple": true` on the field when a record should keep more than one file.

## In this section

- [File storage and limits](files/storage.md): Where files are stored, upload limits, and file field types.

## File Serving

All files stored in the database are accessible via:

```
GET /api/v1/files/<entity>/<filename>
```

- `<entity>`: The entity (table) name the file is associated with
- `<filename>`: The name of the file to retrieve

**Example:**

```bash
curl http://localhost:7070/api/v1/files/posts/image123.jpg
```

The endpoint returns the file if the catalog row and disk file both exist. A missing catalog row or file is **404**. Unsafe stored names are **400**.

Unprotected fields with default rules still follow the entity **get** rule. Protected fields require authentication even when the URL is known. After a per-file rule override, that file's own get rule is evaluated, and custom expressions can read the owning record as `@record`.

```bash
curl -X PATCH http://localhost:7070/api/v1/files/posts/image123.jpg \
  -H "Authorization: Bearer <admin-or-owner-token>" \
  -H "Content-Type: application/json" \
  -d '{"get":{"mode":"auth"}}'
```

Admins and the recorded file owner can override `get`, `update`, and `delete` rules for one file. Guests receive **401**; other users receive **403**.

---

## Creating Records with Files

To create a record with file uploads, send a POST request using `multipart/form-data`:

**Endpoint:** `POST /api/v1/entities/<entity>`

**Example using curl:**

```bash
curl -X POST http://localhost:7070/api/v1/entities/posts \
  -H "Authorization: Bearer <token>" \
  -F "title=My Post" \
  -F "content=Post content" \
  -F "image=@/path/to/image.jpg"
```

**Example using JavaScript (FormData):**

```javascript
const formData = new FormData();
formData.append('title', 'My Post');
formData.append('content', 'Post content');
formData.append('image', fileInput.files[0]);

fetch('http://localhost:7070/api/v1/entities/posts', {
  method: 'POST',
  headers: {
    'Authorization': 'Bearer ' + token
  },
  body: formData
});
```

The backend processes and stores the files, associating them with the new record. File names are stored in the database record.

---

## Updating Files in Records

To update files associated with a record, send a PATCH request with `multipart/form-data`:

**Endpoint:** `PATCH /api/v1/entities/<entity>/<id>`

**Example:**

```bash
curl -X PATCH http://localhost:7070/api/v1/entities/posts/123 \
  -H "Authorization: Bearer <token>" \
  -F "title=Updated Title" \
  -F "image=@/path/to/new-image.jpg"
```

Omitting a file field leaves the stored files unchanged. Use PocketBase-style modifiers on multipart or JSON updates:

- `gallery+` appends files
- `gallery-` removes the listed stored names
- sending `gallery: []` or `null` clears the field
- sending a full replacement array still replaces the stored set

---

## Deleting Files

To delete a file from a record, PATCH the field to `null` or `[]`, or send the stored name on `field-`.

**Example:**

```bash
# Clear the file field
curl -X PATCH http://localhost:7070/api/v1/entities/posts/123 \
  -H "Authorization: Bearer <token>" \
  -H "Content-Type: application/json" \
  -d '{"title": "Updated", "image": null}'
```

A JSON PATCH that omits the file field keeps the stored files. Clearing the field removes the bytes, catalog row, and record filename.
