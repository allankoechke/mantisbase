---
title: Admin dashboard
description: Manage schemas, records, users, and settings in the browser.
group: start
order: 30
label: Admin dashboard
---

The MantisBase Admin Dashboard is a comprehensive web-based interface accessible at `/mb` (e.g., `http://localhost:7070/mb`). It provides a visual alternative to the REST API for managing your backend.

## Dashboard Features

### MbEntity Management
- **Browse Entities** - View all entities (tables) in your database. Entities with `has_api: false` are marked in the list.
- **View Records** - Browse records in any entity and open a record detail drawer with expanded relations and opt-in secret reveal
- **Create Records** - Add new records through forms that apply defaults, constraints, and validators
- **Edit Records** - Update existing records, sending only the fields that changed
- **Delete Records** - Remove records with confirmation
- **Batch Operations** - Edit or delete selected records and import records from JSON through the batch API

### Schema Management
- **Schema Builder** - Create and configure entity schemas visually, rename entities, and toggle `has_api`
- **Field Management** - Add, edit, and remove fields with types, constraints, validators, and file options
- **Indexes** - Define and change indexes, including unique indexes
- **Access Rules Configuration** - Set up access control rules with a user-friendly interface
- **Foreign Key Setup** - Configure relationships between entities, including update and delete policies
- **View MbEntity Support** - Create and manage SQL view entities

### Data Exploration
- **Search & Filter** - Combine filter conditions with equality, range, `in`, `like`, and null checks
- **Sorting & Projection** - Sort by up to 5 columns and choose which columns to load
- **Expand** - Show related records for foreign-key columns
- **Pagination** - Cursor pagination with a configurable page size
- **Real-time Updates** - The open table refreshes on insert, update, and delete
- **API Docs** - Each entity has a generated reference with SDK and curl examples, parameters, and sample responses for its queries, batch writes, files, realtime topics, and enabled auth routes

### Files
- **Record Files** - Upload, preview, append, remove, and replace files on records
- **Per-file Rules** - Override `get`, `update`, and `delete` rules for a single file
- **Custom Files** - Upload, list, secure, and delete custom files at `/mb/files`

### User Management
- **Authentication Entities** - Manage auth-type entities and their login methods
- **User Accounts** - View and manage user accounts and send verification and password-reset emails
- **Admin Accounts** - Manage admin users
- **API Keys** - Create and revoke admin and user API keys with expiry and permissions
- **OAuth** - Configure OAuth providers and enable them per entity

### System Management
- **Realtime** - Manage channels and inspect live events over SSE or WebSocket at `/mb/realtime`
- **Metrics** - View request, latency, and database metrics at `/mb/metrics` when metrics are enabled
- **Logs Viewer** - Filter system logs by level and time and inspect their details
- **Health Status** - Monitor system health
- **Configuration** - View and manage system settings, including SMTP credentials at `/mb/settings/smtp`
- **Backups & Updates** - Create backups and check for or apply server updates

## Accessing the Dashboard

1. **Create an Admin Account** (if not already created):
   ```bash
   ./mantisbase admins --add admin@example.com your_password
   ```

2. **Navigate to Dashboard**:
   ```
   http://localhost:7070/mb
   ```

3. **Login** with your admin credentials

## Demo Mode

Set `MB_DEMO=1` to run the dashboard as a public demo. The dashboard then shows a banner with the demo credentials `admin@example.com` and `test12345`, each with a copy button, and prefills the login form. After login, the banner tells visitors that demo site data is reset every 30 minutes. MantisBase does not perform that reset, so schedule it separately. The flag only changes the dashboard, so create the matching admin account first:

```bash
./mantisbase admins --add admin@example.com test12345
MB_DEMO=1 MB_DISABLE_ADMIN_MUTATIONS=1 MB_DISABLE_CONFIG_MUTATIONS=1 ./mantisbase serve
```

`MB_DISABLE_ADMIN_MUTATIONS` and `MB_DISABLE_CONFIG_MUTATIONS` keep visitors from changing the demo admin or the server settings.

## Dashboard Requirements

- **Admin Authentication Required** - Only users authenticated as admins can access the dashboard
- **Modern Browser** - Works best with Chrome, Firefox, Safari, or Edge (latest versions)
- **JavaScript Enabled** - The dashboard requires JavaScript to function
