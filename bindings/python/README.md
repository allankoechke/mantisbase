# mantisbase (Python)

Python bindings for [MantisBase](https://github.com/allankoechke/mantisbase), a C++20 backend-as-a-service. This is the secondary embedding path: import the package and drive the server, database, auth, files, and realtime API from Python. JavaScript stays first-class for in-process extensions and migrations; set `scripts_dir` if the Python app should load those same scripts.

```bash
pip install mantisbase
```

Wheels are published for CPython 3.10–3.14 on Linux (x86-64 and aarch64), Windows x86-64, and macOS Apple Silicon (arm64). Windows ARM64 wheels start at 3.11. The repaired wheel vendors the engine library. Python 3.9 and Intel Macs can build from source and have no wheel.

Pre-release tags are published with a PEP 440 marker: `v0.5.0-alpha.1` is `0.5.0a1`, `v0.5.0-beta.1` is `0.5.0b1`, and `v0.5.0-rc.1` is `0.5.0rc1`. Install one with `pip install mantisbase==0.5.0b1`. `pip install mantisbase` still selects the newest stable release.

Full API reference: <https://allankoechke.github.io/mantisbase/docs_python.html>

Source for that page: <https://github.com/allankoechke/mantisbase/blob/master/doc/python.md>

```python
import mantisbase

app = mantisbase.App(port=8080, data_dir="./data", dev=True)

app.create_schema({
    "name": "notes",
    "type": "base",
    "fields": [{"name": "title", "type": "string", "required": True}],
})


@app.router.get("/notes/{id}")
def read_note(req, res):
    note = app.entity("notes").read(req.path_param("id"))
    if note is None:
        res.json(404, {"error": "Note not found"})
        return
    res.json(200, note)


app.start()
```

Pass `secret_key` (or set `MB_JWT_SECRET`) before `start()` in production. Without a signing key, and without `dev=True`, the process exits.

The bindings cover routing and middleware, request and response helpers, SQL queries and transactions, entity CRUD, schema management, JWT sessions, API keys, OAuth, files, settings, logs, realtime fan-out, mail, and the small `mantisbase.utils` helpers. Method names and arguments are listed in the [Python bindings guide](https://allankoechke.github.io/mantisbase/docs_python.html).

`help(mantisbase.App.start)` shows the signature nanobind writes into `__doc__`. The wheel ships `mantisbase.pyi` beside the extension, so editors and type checkers see `port`, `data_dir`, and the other constructor arguments, plus the rest of the public methods. At runtime `App(...)` is still `**kwargs`, and unknown keywords are ignored. The guide is the reference for behavior past those signatures.

## Threading

Route handlers run on MantisBase worker threads. The GIL is held around Python callbacks and released during database and filesystem work.

## Building from source

Build and install the shared library, then point the bindings at that prefix:

```bash
cmake -B build -DMB_BUILD_SHARED_LIB=ON
cmake --build build
cmake --install build --prefix ./install

pip install -e bindings/python \
  --config-settings=cmake.define.CMAKE_PREFIX_PATH=$PWD/install
```

Requires CMake >= 3.22, a C++20 compiler, and Python >= 3.9. `nanobind` and `scikit-build-core` are fetched by pip. Point the loader at the installed engine library: `LD_LIBRARY_PATH` for `libmantisbase.so`, `DYLD_LIBRARY_PATH` for `libmantisbase.dylib`, or `PATH` for `libmantisbase.dll`. A Python outside the published wheel set builds this sdist and still needs that library. The sdist does not compile the engine.

Wheel production is described in `.github/workflows/bindings-python.yml`.

## Tests

With a wheel installed in the active environment, from the repository root:

```bash
python -m unittest discover -s bindings/python/tests -v
```

The suite starts a temporary SQLite server and checks schemas, entity CRUD, SQL transactions, JWT and API keys, files, the mock mailer, and HTTP routes. CI runs it against every repaired wheel.

## License

MIT
