---
title: Files
description: Upload, serve, update, and delete files attached to records.
group: files
order: 220
label: Upload and serve
---

MantisBase supports file uploads and management for database records. Files can be associated with records through `file` fields and are stored on disk with references in the database. Set `"multiple": true` on the field when a record should keep more than one file.

---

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

---

## File Storage

Files are stored under a `files/` subdirectory inside the data directory:

```
<dataDir>/files/<entity>/<filename>
```

For example, if `dataDir` is `./data` and entity is `posts`, a file `image.jpg` would be stored at:

```
./data/files/posts/image.jpg
```

### Filename Sanitization

Uploaded filenames are automatically sanitized before storage:

- A unique 12-character id is prepended (e.g., `abC82xM01qP_image.jpg`) to prevent collisions
- Invalid characters (control characters, `><:"/\|?*+`, spaces, tabs, `%`, `=`) are replaced with underscores
- Consecutive underscores are collapsed
- Leading and trailing spaces or dots are trimmed
- The stem is shortened with `...` in the middle when the sanitized name would exceed 50 characters before the id
- If the result is empty after sanitization, the filename falls back to `"unnamed"`
- Stored names must be a single basename: empty names, `.` / `..`, path separators, and control characters are rejected with **400**

### Path Traversal Protection

MantisBase uses multi-layered path traversal prevention on all file operations. Any request whose resolved path escapes the entity's storage directory is rejected with a `400 Bad Request` error.

### Upload Limits

- **File size**: uploads larger than the `maxFileSize` application setting (bytes, default `10485760` / 10 MiB) are rejected with **413 Payload Too Large**.
- **File types**: uploads are restricted to an allow-list of extensions (images, audio/video, common documents and archives, and plain-text/data formats). Anything else is rejected with **415 Unsupported Media Type**. After the extension check, magic bytes are sniffed for types with a reliable signature. A renamed binary such as `malware.exe` uploaded as `notes.pdf` is also **415**. Text-like types stay on the extension plus a check that the bytes are not a known binary.
- **Field options**: `maxSelect` caps how many files a field may hold (default 1; `"multiple": true` implies at least 2). `mimeTypes` narrows the global allow-list. `maxSize` overrides `maxFileSize` for that field. Exceeding `maxSelect` is **400**.

**Allowed extensions:**

`.jpg`, `.jpeg`, `.png`, `.gif`, `.bmp`, `.webp`, `.ico`, `.tiff`, `.tif`, `.svg`, `.pdf`, `.doc`, `.docx`, `.xls`, `.xlsx`, `.ppt`, `.pptx`, `.odt`, `.ods`, `.odp`, `.txt`, `.csv`, `.tsv`, `.rtf`, `.zip`, `.gz`, `.tar`, `.7z`, `.rar`, `.json`, `.xml`, `.yaml`, `.yml`, `.mp3`, `.wav`, `.ogg`, `.flac`, `.mp4`, `.avi`, `.mov`, `.webm`, `.mkv`

### Serving Files

`GET /api/v1/files/:entity/:file` resolves the `mb_files` catalog row first. Unprotected files that still use the copied entity rule follow the entity **get** rule (admin short-circuit, then mode/entity filter). Protected fields and overridden files use the file get rule. Custom file rules receive the owning record as `@record`, so `@auth.id == @record.owner_id` works.

Served files set `X-Content-Type-Options: nosniff`. Images other than SVG, plus video and audio, use `Content-Disposition: inline`. Other types, including PDF and SVG, use `attachment` so the browser downloads them. The filename in that header is sanitized. `GET /api/v1/files/@scripts/:file` uses the same headers.

### Custom files

Authenticated clients can store files that are not attached to an entity record under `<dataDir>/files/@scripts/<ownerId>/`:

| Method | Path | Purpose |
|---|---|---|
| `POST` | `/api/v1/files` | Upload one multipart file |
| `GET` | `/api/v1/files` | List the caller's files (admins list all) |
| `GET` | `/api/v1/files/@scripts/:file` | Serve a custom file |
| `PATCH` | `/api/v1/files/@scripts/:file` | Override readability rules |
| `DELETE` | `/api/v1/files/@scripts/:file` | Delete a custom file |

Guests receive **401**. The owner can read and delete; another user receives **403** unless the file get rule allows it. Served custom files use the same `Content-Disposition` and `nosniff` headers as entity files.

---

## Field Types

File uploads use the `file` field type. Whether a field stores one file or many is a schema setting:

- **`{"type": "file"}`** — one filename string. `"multiple"` defaults to `false`.
- **`{"type": "file", "multiple": true}`** — JSON array of filenames.
- Optional file field keys: `maxSelect`, `mimeTypes`, `maxSize`, `protected`.

When defining your schema:

```json
{
  "name": "posts",
  "fields": [
    {"name": "title", "type": "string"},
    {"name": "image", "type": "file"},
    {"name": "attachments", "type": "file", "multiple": true}
  ]
}
```

Existing schemas that still use type `files` are rewritten on startup to `file` with `"multiple": true`. Incoming schema writes that send type `files` are accepted and stored in the new shape.

---

## Important Notes

- Always use the correct entity name and field names as defined in your schema
- For `file` fields with `"multiple": true`, omit the field to keep stored files, or use `field+` / `field-`
- File operations are transactional with record creation/updates
- Files are automatically deleted when records are deleted, and the catalog row is removed with them
- File names are sanitized to ensure filesystem safety
- **Runtime:** Set environment variable `MB_DISABLE_FILE_UPLOADS=1` to disable file uploads; the API responds with **503**
- Uploaded files live under `<dataDir>/files` and are included in `mantisbase backup` and `POST /api/v1/sys/backups` unless the backup opts out. See [Backups](sys.md#backups)

