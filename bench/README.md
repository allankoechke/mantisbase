# Benchmarks

Two tools live here:

| Tool | What it measures |
|------|------------------|
| `mantisbase_bench` + `scripts/run_bench.sh` | Google Benchmark latency and throughput for HTTP, CRUD, and SSE |
| `scripts/run_hub_bench.sh` | Hub quota: one server process, timed scenarios, RSS / CPU / disk |

Configure with `-DMB_BUILD_BENCHMARKS=ON`. Prefer a **Release** build for numbers you will size from.

```bash
cmake -B cmake-build-release -DCMAKE_BUILD_TYPE=Release -DMB_BUILD_BENCHMARKS=ON
cmake --build cmake-build-release --target mantisbase_bench --target mantisbase_app
```

Hub sizing is a nightly or lab job. It is not a pull-request gate. Login CPU will exceed CRUD CPU at modest rates because of bcrypt. Report that; do not weaken the hash to win the chart.

## Microbenchmarks

```bash
bench/scripts/run_bench.sh --runs 3 --repetitions 5 --build --build-dir cmake-build-release
```

Each run writes:

- `bench-results/<tag>_<ts>_runN.json` — Google Benchmark output
- `bench-results/<tag>_<ts>_runN.resources.csv` — per-second samples of the **bench process**
- `bench-results/<tag>_<ts>_runN.resources.json` — RSS / millicores summary

`mantisbase_bench` hosts the server **in-process**, so those samples include the load generator. Use them as a coarse check next to the JSON. Hub quotas come from `run_hub_bench.sh`.

Pass `--no-sample` to skip the sampler.

`BM_SSEConcurrentConnections` records the `connected` counter. `BM_SSEFanout` records subscriber count and process RSS. The 1024 SSE cap (`realtimeMaxSseConnections`) is exercised by the hub SSE scenarios.

## Hub sizing

Hub planning is one process per project: one SQLite file, one pool, in-memory rate limits, one realtime worker.

```bash
# Full windows: 60s warmup, 3 minutes measured, 3 repeats
bench/scripts/run_hub_bench.sh --build --build-dir cmake-build-release

# Tooling smoke
bench/scripts/run_hub_bench.sh --quick --build-dir cmake-build-release
```

The script starts `mantisbase serve`, then for each scenario runs warmup (discarded) and a measured window while `sample_proc.py` reads `/proc/<pid>` once a second.

| Scenario | What it sizes |
|----------|----------------|
| `idle` | Baseline RSS, threads, WAL |
| `read_50`, `read_200` | CPU per read (`limit=50`) |
| `write_20`, `write_100` | WAL growth, change-log churn |
| `sse_100`, `sse_500`, `sse_1024` | RSS per idle SSE connection, up to the 1024 cap |
| `sse_write_200_20` | Fan-out CPU: 200 SSE clients + 20 writes/s |
| `login_20` | bcrypt CPU, separate from CRUD |
| `upload_5mb` | Disk and pool hold time at a low upload rate |
| `wide_json` | Trigger payload size for wide JSON entities |

Output lands in `bench-results/hub_<ts>/`:

| File | Contents |
|------|----------|
| `<scenario>_rN.csv` | One row per second: `rss_kb`, `hwm_kb`, `threads`, `millicores`, disk bytes |
| `<scenario>_rN.resources.json` | Window summary: RSS avg/p95/max, peak HWM, millicores avg/p95, last disk sizes |
| `<scenario>_rN.load.json` | Offered load: ok/errors, achieved rps, SSE connected counts |
| `summary.json` | All scenarios and repeats |
| `server.log` | Server stdout/stderr |

### How to read the files for a quota

1. **Memory floor** — `idle` `rss_kb_avg` (and `threads_max`). This is the process with no offered load.
2. **SSE memory** — compare `sse_100` / `sse_500` / `sse_1024` `rss_kb_max` to idle. Divide the delta by `sse_connected` in the matching `load.json`. Confirm `sse_connected` reached the requested count; `1024` is the default cap.
3. **CPU** — use `millicores_avg` and `millicores_p95`. 1000 millicores is one fully busy core. Size the request from p95 of the target mix (reads, writes, SSE fan-out), not from idle.
4. **Login** — `login_20` millicores are bcrypt. Keep them in a separate budget from CRUD.
5. **Disk** — CSV columns `mantis_db_bytes`, `wal_bytes`, `logs_db_bytes`, `files_bytes`. Write and upload scenarios should show WAL and `files/` growth. Peak RSS for the quota is `rss_kb_max` in the measured window; `hwm_kb` is the process high-water mark since start.
6. **Repeats** — take the median of the per-repeat summaries in `summary.json`.

`sample_proc.py` is Linux-only (`/proc`). Equivalent one-liners: `pidstat -p $PID -r -u 1`.

Sampling uses `/proc/<pid>/stat` `utime`+`stime` and `/proc/<pid>/status` `VmRSS` / `VmHWM`.