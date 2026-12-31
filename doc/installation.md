---
title: Installation
description: Install MantisBase from a binary, Docker, or source.
group: start
order: 20
label: Installation
---

Getting started with **MantisBase** is simple. You can use the prebuilt binaries for a quick start, or embed the source code directly into your own C++ project.

## Installation Options

MantisBase is available as:

- ✅ **Precompiled binaries** for **Windows**, **Linux** and **macOS** (64-bit)
    - You can find them in the [Releases section](https://github.com/allankoechke/mantisbase/releases).
  > _64-bit builds are provided for Linux (x86-64, ARM64), Windows (x86-64, ARM64) and macOS Apple Silicon. Intel Macs can build from source._

- 💻 **Source code** for embedding into your own C++ application
    - See the [Embedding MantisBase](embedding.md) guide for details.
- 🟨 **JavaScript extensions** — put `main.mb.js` in the scripts directory and `*.js` migrations beside it, then follow the [Scripting Guide](scripting.md).
- 🐍 **Python package** — secondary embedding: `pip install mantisbase` for CPython 3.10–3.14 (Windows ARM64 from 3.11), then follow the [Python Bindings](python.md) guide.

---

## Using Precompiled Binaries

Each release includes zipped binaries named like:

### Setup Steps:

1. **Download** the appropriate zip file from [Releases](https://github.com/allankoechke/mantisbase/releases).
2. **Extract** it using your preferred archive tool.
3. Inside, you’ll find the `mantisbase` binary.

Place the binary wherever you want, then run it directly from the terminal.

Later, `./mantisbase update --check` reports whether GitHub has a newer release, and `./mantisbase update` downloads that release and replaces the binary. See [Command Line Usage](cmd.md#update).

---

## Running MantisBase

Once extracted, run the app like this:

```bash
./mantisbase serve
```

This starts the MantisBase server on port 7070, bound to localhost. You can now access its REST API or embedded dashboard.

## Build from Source

```bash
git clone --recurse-submodules https://github.com/allankoechke/mantisbase.git
cd mantisbase
cmake -B build
cmake --build build
./build/bin/mantisbase serve
```

## Admin Dashboard

MantisBase includes a powerful web-based admin dashboard that provides a visual interface for managing your data. The dashboard is **essential** for development and data management:

- **Visual Data Management** - View, create, edit, and delete records through an intuitive interface
- **Schema Management** - Create and configure entity schemas without writing API calls
- **Access Control Configuration** - Set up access rules visually
- **Real-time Data Exploration** - Browse your data with search, filtering, and pagination

![MantisBase Admin Dashboard](../assets/mantisbase-admin.png)

After creating an admin account (see [Quick Start Guide](QuickStart.md)), access the dashboard at `http://localhost:7070/mb`. The dashboard provides a complete GUI alternative to the REST API, making it perfect for non-technical users and rapid development.

## Next Steps
- Extend the server with [JavaScript](scripting.md): custom routes, hooks, and migrations.
- Learn how to [Embed MantisBase](embedding.md) into your C++ app (own a `MantisBase` instance via `create()`).
- Install the [Python bindings](python.md) with `pip install mantisbase` when you want to embed from Python.
- Explore the [REST API generation](api.md) to build your app.
- Read [Authentication API](auth.md) for JWT, API keys, and OAuth.
- Access the [Admin Dashboard](QuickStart.md#2-access-the-admin-dashboard) to manage your data visually.

---