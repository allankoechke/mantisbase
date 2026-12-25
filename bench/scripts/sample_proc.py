#!/usr/bin/env python3
"""Sample RSS, CPU, threads, and on-disk size for one process.

Linux only: reads /proc/<pid>/stat and /proc/<pid>/status once a second
(or --interval). Millicores are 1000 * cpu_seconds / wall_seconds, so
1000 millicores is one fully busy core.

Writes a CSV of per-second samples and a JSON summary with averages and
p95. Stops when the process exits or the sampler receives SIGTERM/SIGINT.
"""
from __future__ import annotations

import argparse
import csv
import json
import os
import signal
import sys
import time
from pathlib import Path
from statistics import mean


STOP = False


def request_stop(_signum, _frame) -> None:
    global STOP
    STOP = True


def clk_tck() -> int:
    try:
        return int(os.sysconf("SC_CLK_TCK"))
    except (ValueError, OSError, AttributeError):
        return 100


def percentile(values: list[float], pct: float) -> float:
    if not values:
        return 0.0
    ordered = sorted(values)
    if len(ordered) == 1:
        return ordered[0]
    rank = (len(ordered) - 1) * (pct / 100.0)
    lo = int(rank)
    hi = min(lo + 1, len(ordered) - 1)
    frac = rank - lo
    return ordered[lo] * (1.0 - frac) + ordered[hi] * frac


def read_cpu_ticks(pid: int) -> tuple[int, int] | None:
    try:
        text = Path(f"/proc/{pid}/stat").read_text()
    except OSError:
        return None
    rparen = text.rfind(")")
    if rparen < 0:
        return None
    fields = text[rparen + 2 :].split()
    # After comm: state is field 3, utime is field 14, stime is field 15.
    if len(fields) < 13:
        return None
    return int(fields[11]), int(fields[12])


def read_status(pid: int) -> dict[str, int] | None:
    try:
        lines = Path(f"/proc/{pid}/status").read_text().splitlines()
    except OSError:
        return None
    out = {"rss_kb": 0, "hwm_kb": 0, "threads": 0}
    for line in lines:
        if line.startswith("VmRSS:"):
            out["rss_kb"] = int(line.split()[1])
        elif line.startswith("VmHWM:"):
            out["hwm_kb"] = int(line.split()[1])
        elif line.startswith("Threads:"):
            out["threads"] = int(line.split()[1])
    return out


def file_size(path: Path) -> int:
    try:
        return path.stat().st_size
    except OSError:
        return 0


def dir_size(path: Path) -> int:
    if not path.is_dir():
        return 0
    total = 0
    for root, _dirs, files in os.walk(path):
        for name in files:
            total += file_size(Path(root) / name)
    return total


def disk_snapshot(data_dir: Path | None) -> dict[str, int]:
    empty = {
        "mantis_db_bytes": 0,
        "wal_bytes": 0,
        "logs_db_bytes": 0,
        "files_bytes": 0,
    }
    if data_dir is None:
        return empty
    return {
        "mantis_db_bytes": file_size(data_dir / "mantis.db"),
        "wal_bytes": file_size(data_dir / "mantis.db-wal"),
        "logs_db_bytes": file_size(data_dir / "mantis_logs.db"),
        "files_bytes": dir_size(data_dir / "files"),
    }


def pid_alive(pid: int) -> bool:
    return Path(f"/proc/{pid}").exists()


def write_summary(path: Path, pid: int, rows: list[dict], started: float) -> dict:
    millicores = [float(r["millicores"]) for r in rows if r["millicores"] != ""]
    rss = [int(r["rss_kb"]) for r in rows]
    hwm = [int(r["hwm_kb"]) for r in rows]
    threads = [int(r["threads"]) for r in rows]
    last = rows[-1] if rows else {}
    summary = {
        "pid": pid,
        "samples": len(rows),
        "duration_s": round(time.time() - started, 3),
        "rss_kb_avg": round(mean(rss), 1) if rss else 0,
        "rss_kb_p95": round(percentile([float(v) for v in rss], 95), 1) if rss else 0,
        "rss_kb_max": max(rss) if rss else 0,
        "hwm_kb": max(hwm) if hwm else 0,
        "threads_max": max(threads) if threads else 0,
        "millicores_avg": round(mean(millicores), 1) if millicores else 0,
        "millicores_p95": round(percentile(millicores, 95), 1) if millicores else 0,
        "disk": {
            "mantis_db_bytes": int(last.get("mantis_db_bytes", 0) or 0),
            "wal_bytes": int(last.get("wal_bytes", 0) or 0),
            "logs_db_bytes": int(last.get("logs_db_bytes", 0) or 0),
            "files_bytes": int(last.get("files_bytes", 0) or 0),
        },
    }
    path.write_text(json.dumps(summary, indent=2) + "\n")
    return summary


def sample_loop(pid: int, csv_path: Path, json_path: Path, data_dir: Path | None,
                interval: float) -> int:
    if sys.platform != "linux":
        print("sample_proc.py requires Linux /proc", file=sys.stderr)
        return 2
    if not pid_alive(pid):
        print(f"pid {pid} is not running", file=sys.stderr)
        return 2

    ticks_hz = clk_tck()
    csv_path.parent.mkdir(parents=True, exist_ok=True)
    fieldnames = [
        "ts",
        "elapsed_s",
        "rss_kb",
        "hwm_kb",
        "threads",
        "utime_ticks",
        "stime_ticks",
        "millicores",
        "mantis_db_bytes",
        "wal_bytes",
        "logs_db_bytes",
        "files_bytes",
    ]
    rows: list[dict] = []
    started = time.time()
    prev_cpu = None
    prev_wall = None

    with csv_path.open("w", newline="") as fh:
        writer = csv.DictWriter(fh, fieldnames=fieldnames)
        writer.writeheader()
        while not STOP and pid_alive(pid):
            now = time.time()
            cpu = read_cpu_ticks(pid)
            status = read_status(pid)
            if cpu is None or status is None:
                break
            millicores: float | str = ""
            if prev_cpu is not None and prev_wall is not None:
                delta_ticks = (cpu[0] + cpu[1]) - (prev_cpu[0] + prev_cpu[1])
                delta_wall = now - prev_wall
                if delta_wall > 0:
                    millicores = round((delta_ticks / ticks_hz) / delta_wall * 1000.0, 1)
            disk = disk_snapshot(data_dir)
            row = {
                "ts": f"{now:.3f}",
                "elapsed_s": f"{now - started:.3f}",
                "rss_kb": status["rss_kb"],
                "hwm_kb": status["hwm_kb"],
                "threads": status["threads"],
                "utime_ticks": cpu[0],
                "stime_ticks": cpu[1],
                "millicores": millicores,
                **disk,
            }
            writer.writerow(row)
            fh.flush()
            rows.append(row)
            prev_cpu = cpu
            prev_wall = now
            deadline = now + interval
            while not STOP and pid_alive(pid) and time.time() < deadline:
                time.sleep(min(0.1, deadline - time.time()))

    write_summary(json_path, pid, rows, started)
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", type=int, required=True)
    parser.add_argument("--csv", required=True, help="Per-second sample CSV")
    parser.add_argument("--json", required=True, help="Summary JSON")
    parser.add_argument("--data-dir", default="", help="Server data directory for disk sizes")
    parser.add_argument("--interval", type=float, default=1.0)
    args = parser.parse_args()

    signal.signal(signal.SIGTERM, request_stop)
    signal.signal(signal.SIGINT, request_stop)

    data_dir = Path(args.data_dir) if args.data_dir else None
    return sample_loop(args.pid, Path(args.csv), Path(args.json), data_dir, args.interval)


if __name__ == "__main__":
    sys.exit(main())
