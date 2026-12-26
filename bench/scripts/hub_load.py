#!/usr/bin/env python3
"""Drive one hub-sizing scenario against a running mantisbase server.

Prints a JSON object with achieved request counts, errors, and SSE
connection counts. Stdlib only.
"""
from __future__ import annotations

import argparse
import http.client
import json
import os
import selectors
import socket
import sys
import threading
import time
import uuid
from concurrent.futures import ThreadPoolExecutor, as_completed
from urllib.parse import urlparse


PUBLIC_RULES = {
    "list": {"mode": "public", "expr": ""},
    "get": {"mode": "public", "expr": ""},
    "add": {"mode": "public", "expr": ""},
    "update": {"mode": "public", "expr": ""},
    "delete": {"mode": "public", "expr": ""},
}

WIDE_FIELDS = [f"col_{i:02d}" for i in range(16)]
WIDE_VALUE = "w" * 256
UPLOAD_BYTES = 5 * 1024 * 1024


class Http:
    def __init__(self, base_url: str, token: str = "") -> None:
        parsed = urlparse(base_url)
        self.host = parsed.hostname or "127.0.0.1"
        self.port = parsed.port or 80
        self.token = token

    def request(self, method: str, path: str, body: bytes | None = None,
                content_type: str = "", timeout: float = 30.0,
                auth: bool = False) -> tuple[int, bytes]:
        conn = http.client.HTTPConnection(self.host, self.port, timeout=timeout)
        headers = {}
        if content_type:
            headers["Content-Type"] = content_type
        if auth and self.token:
            headers["Authorization"] = f"Bearer {self.token}"
        try:
            conn.request(method, path, body=body, headers=headers)
            resp = conn.getresponse()
            data = resp.read()
            return resp.status, data
        except OSError:
            return 0, b""
        finally:
            conn.close()

    def json(self, method: str, path: str, payload=None, auth: bool = False,
             timeout: float = 30.0) -> tuple[int, dict]:
        body = None if payload is None else json.dumps(payload).encode()
        status, raw = self.request(
            method, path, body=body, content_type="application/json" if body else "",
            timeout=timeout, auth=auth)
        try:
            parsed = json.loads(raw.decode() or "{}")
        except json.JSONDecodeError:
            parsed = {}
        return status, parsed


def wait_health(http: Http, seconds: float = 20.0) -> bool:
    deadline = time.time() + seconds
    while time.time() < deadline:
        status, _ = http.request("GET", "/api/v1/health", timeout=2.0)
        if status == 200:
            return True
        time.sleep(0.2)
    return False


def post_schema(http: Http, schema: dict) -> None:
    status, body = http.json("POST", "/api/v1/schemas", schema, auth=True)
    if status not in (200, 201, 409):
        raise RuntimeError(f"schema {schema['name']} failed: {status} {body}")


def admin_login(http: Http) -> str:
    status, body = http.json("POST", "/api/v1/sys/admins/login", {
        "identity": "benchadmin@test.com",
        "password": "bench_password_123",
    })
    if status != 200:
        raise RuntimeError(f"admin login failed: {status} {body}")
    return str(body.get("data", {}).get("token", ""))


def setup(http: Http) -> dict:
    http.token = admin_login(http)
    post_schema(http, {
        "name": "bench_items",
        "type": "base",
        "fields": [
            {"name": "title", "type": "string", "required": True},
            {"name": "value", "type": "int"},
        ],
        "rules": PUBLIC_RULES,
    })
    post_schema(http, {
        "name": "bench_users",
        "type": "auth",
        "fields": [
            {"name": "name", "type": "string", "required": True},
            {"name": "email", "type": "string", "required": True, "unique": True},
            {"name": "password", "type": "password", "required": True},
        ],
        "rules": {
            "list": {"mode": "auth", "expr": ""},
            "get": {"mode": "auth", "expr": ""},
            "add": {"mode": "public", "expr": ""},
            "update": {"mode": "auth", "expr": ""},
            "delete": {"mode": "", "expr": ""},
        },
    })
    post_schema(http, {
        "name": "bench_files",
        "type": "base",
        "fields": [
            {"name": "title", "type": "string", "required": True},
            {"name": "attachment", "type": "file"},
        ],
        "rules": PUBLIC_RULES,
    })
    post_schema(http, {
        "name": "bench_wide",
        "type": "base",
        "fields": [{"name": name, "type": "string"} for name in WIDE_FIELDS],
        "rules": PUBLIC_RULES,
    })

    for i in range(80):
        status, body = http.json("POST", "/api/v1/entities/bench_items",
                                 {"title": f"seed_{i}", "value": i})
        if status not in (200, 201):
            raise RuntimeError(f"seed bench_items failed: {status} {body}")
    status, body = http.json("POST", "/api/v1/entities/bench_users", {
        "name": "Bench User",
        "email": "benchuser@test.com",
        "password": "bench_password_123",
    })
    if status not in (200, 201, 409):
        raise RuntimeError(f"seed bench_users failed: {status} {body}")
    wide = {name: WIDE_VALUE for name in WIDE_FIELDS}
    for _ in range(20):
        status, body = http.json("POST", "/api/v1/entities/bench_wide", wide)
        if status not in (200, 201):
            raise RuntimeError(f"seed bench_wide failed: {status} {body}")

    return {"admin_token": http.token}


def paced(duration: float, rps: float, workers: int, fn) -> dict:
    stop_at = time.time() + duration
    interval = 1.0 / rps if rps > 0 else duration
    ok = 0
    err = 0
    lock = threading.Lock()

    def one() -> None:
        nonlocal ok, err
        success = fn()
        with lock:
            if success:
                ok += 1
            else:
                err += 1

    with ThreadPoolExecutor(max_workers=max(1, workers)) as pool:
        futures = []
        next_at = time.time()
        while time.time() < stop_at:
            futures.append(pool.submit(one))
            next_at += interval
            sleep_for = next_at - time.time()
            if sleep_for > 0:
                time.sleep(sleep_for)
        for fut in as_completed(futures):
            fut.result()

    elapsed = max(duration, 0.001)
    return {
        "ok": ok,
        "errors": err,
        "target_rps": rps,
        "achieved_rps": round(ok / elapsed, 2),
    }


def read_metrics_sse(http: Http) -> int | None:
    status, raw = http.request("GET", "/api/v1/metrics", timeout=5.0)
    if status != 200:
        return None
    for line in raw.decode(errors="replace").splitlines():
        if line.startswith("mantisbase_sse_connections "):
            try:
                return int(float(line.split()[1]))
            except (IndexError, ValueError):
                return None
    return None


def open_sse(host: str, port: int, path: str, timeout: float = 10.0) -> socket.socket | None:
    sock = socket.create_connection((host, port), timeout=timeout)
    req = (
        f"GET {path} HTTP/1.1\r\n"
        f"Host: {host}:{port}\r\n"
        "Accept: text/event-stream\r\n"
        "Connection: keep-alive\r\n"
        "\r\n"
    )
    sock.sendall(req.encode())
    sock.settimeout(timeout)
    buf = b""
    try:
        while b"\r\n\r\n" not in buf:
            chunk = sock.recv(4096)
            if not chunk:
                sock.close()
                return None
            buf += chunk
    except OSError:
        sock.close()
        return None
    header = buf.split(b"\r\n\r\n", 1)[0].decode(errors="replace")
    status_line = header.split("\r\n", 1)[0]
    if " 200 " not in status_line:
        sock.close()
        return None
    sock.setblocking(False)
    return sock


def wait_sse_idle(http: Http, timeout: float = 15.0) -> int | None:
    deadline = time.time() + timeout
    last = read_metrics_sse(http)
    while time.time() < deadline:
        last = read_metrics_sse(http)
        if last == 0:
            return 0
        time.sleep(0.2)
    return last


def hold_sse(http: Http, count: int, duration: float) -> dict:
    socks: list[socket.socket] = []
    selector = selectors.DefaultSelector()
    path = "/api/v1/realtime?topics=bench_items"
    for _ in range(count):
        sock = open_sse(http.host, http.port, path)
        if sock is None:
            continue
        selector.register(sock, selectors.EVENT_READ)
        socks.append(sock)

    connected = len(socks)
    deadline = time.time() + duration
    # Always occupy the measured window, even if some connects failed.
    while time.time() < deadline:
        timeout = min(1.0, max(0.0, deadline - time.time()))
        if not socks:
            time.sleep(timeout)
            continue
        for key, _mask in selector.select(timeout=timeout):
            sock = key.fileobj
            try:
                data = sock.recv(65536)
            except BlockingIOError:
                continue
            except OSError:
                data = b""
            if not data:
                try:
                    selector.unregister(sock)
                except Exception:
                    pass
                try:
                    sock.close()
                except OSError:
                    pass
                if sock in socks:
                    socks.remove(sock)

    metrics = read_metrics_sse(http)
    held = len(socks)
    for sock in list(socks):
        try:
            selector.unregister(sock)
        except Exception:
            pass
        try:
            sock.close()
        except OSError:
            pass
    selector.close()
    wait_sse_idle(http)
    return {
        "sse_requested": count,
        "sse_connected": connected,
        "sse_held": held,
        "sse_metrics": metrics,
        "ok": connected,
        "errors": count - connected,
    }


def multipart_body(title: str, filename: str, payload: bytes) -> tuple[bytes, str]:
    boundary = "----mbbench" + uuid.uuid4().hex
    parts = [
        f"--{boundary}\r\n"
        f'Content-Disposition: form-data; name="title"\r\n\r\n'
        f"{title}\r\n".encode(),
        (
            f"--{boundary}\r\n"
            f'Content-Disposition: form-data; name="attachment"; filename="{filename}"\r\n'
            f"Content-Type: text/plain\r\n\r\n"
        ).encode()
        + payload
        + b"\r\n",
        f"--{boundary}--\r\n".encode(),
    ]
    return b"".join(parts), f"multipart/form-data; boundary={boundary}"


def run_scenario(http: Http, name: str, duration: float) -> dict:
    if name == "idle":
        time.sleep(duration)
        return {"ok": 1, "errors": 0, "target_rps": 0, "achieved_rps": 0}

    if name.startswith("read_"):
        rps = float(name.split("_", 1)[1])

        def do_read() -> bool:
            status, _ = http.request("GET", "/api/v1/entities/bench_items?limit=50")
            return status == 200

        return paced(duration, rps, workers=min(32, max(4, int(rps))), fn=do_read)

    if name.startswith("write_"):
        rps = float(name.split("_", 1)[1])
        counter = {"n": 0}
        lock = threading.Lock()

        def do_write() -> bool:
            with lock:
                counter["n"] += 1
                n = counter["n"]
            status, _ = http.json(
                "POST", "/api/v1/entities/bench_items",
                {"title": f"write_{n}_{uuid.uuid4().hex[:8]}", "value": n})
            return status in (200, 201)

        return paced(duration, rps, workers=min(32, max(4, int(rps))), fn=do_write)

    if name.startswith("sse_write_"):
        # sse_write_<clients>_<rps>
        _prefix, _kind, clients_s, rps_s = name.split("_", 3)
        clients = int(clients_s)
        rps = float(rps_s)
        result_holder: dict = {}

        def sse_thread() -> None:
            result_holder.update(hold_sse(http, clients, duration))

        t = threading.Thread(target=sse_thread)
        t.start()
        time.sleep(1.0)
        writes = run_scenario(http, f"write_{int(rps)}", max(0.5, duration - 1.0))
        t.join()
        out = dict(result_holder)
        out.update({f"write_{k}": v for k, v in writes.items()})
        return out

    if name.startswith("sse_"):
        count = int(name.split("_", 1)[1])
        return hold_sse(http, count, duration)

    if name == "login_20":
        def do_login() -> bool:
            status, _ = http.json("POST", "/api/v1/auth/bench_users/login", {
                "identity": "benchuser@test.com",
                "password": "bench_password_123",
            })
            return status == 200

        # bcrypt is intentionally expensive; extra workers keep the offered load.
        return paced(duration, 20.0, workers=20, fn=do_login)

    if name == "upload_5mb":
        payload = os.urandom(UPLOAD_BYTES)
        counter = {"n": 0}

        def do_upload() -> bool:
            counter["n"] += 1
            body, ctype = multipart_body(
                f"upload_{counter['n']}", f"bench_{counter['n']}.txt", payload)
            status, _ = http.request(
                "POST", "/api/v1/entities/bench_files",
                body=body, content_type=ctype, timeout=60.0)
            return status in (200, 201)

        # Low rate: disk and pool hold time, not upload throughput.
        return paced(duration, 0.5, workers=2, fn=do_upload)

    if name == "wide_json":
        wide = {field: WIDE_VALUE for field in WIDE_FIELDS}

        def do_wide() -> bool:
            status, _ = http.json("POST", "/api/v1/entities/bench_wide", wide)
            if status not in (200, 201):
                return False
            status, _ = http.request("GET", "/api/v1/entities/bench_wide?limit=50")
            return status == 200

        return paced(duration, 10.0, workers=8, fn=do_wide)

    raise SystemExit(f"unknown scenario: {name}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base-url", required=True)
    parser.add_argument("--token", default="")
    parser.add_argument("--scenario", default="")
    parser.add_argument("--duration", type=float, default=10.0)
    parser.add_argument("--setup", action="store_true")
    args = parser.parse_args()

    http = Http(args.base_url, args.token)
    if not wait_health(http):
        print(json.dumps({"error": "server not ready"}))
        return 2

    if args.setup:
        try:
            info = setup(http)
        except Exception as exc:
            print(json.dumps({"error": str(exc)}))
            return 1
        print(json.dumps(info))
        return 0

    if not args.scenario:
        print("error: --scenario is required unless --setup", file=sys.stderr)
        return 2

    result = run_scenario(http, args.scenario, args.duration)
    result["scenario"] = args.scenario
    result["duration_s"] = args.duration
    print(json.dumps(result))
    return 0


if __name__ == "__main__":
    sys.exit(main())
