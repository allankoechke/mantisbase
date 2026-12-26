#!/usr/bin/env bash
# Hub-sizing scenarios with per-second RSS/CPU samples.
#
# Starts one mantisbase process (one SQLite file, one pool, one realtime
# worker), drives the scenarios from issue #226, and writes CSV/JSON
# samples next to a combined summary.
#
# Usage:
#   bench/scripts/run_hub_bench.sh [options]
#
# Options:
#   --warmup SEC      Warmup window discarded from samples (default: 60)
#   --duration SEC    Measured window (default: 180)
#   --repeats N       Repeats per scenario (default: 3)
#   --quick           Short smoke: warmup 2s, duration 5s, repeats 1
#   --only LIST       Comma-separated scenario names
#   --out-dir DIR     Output dir (default: <repo>/bench-results)
#   --build-dir DIR   CMake build dir holding bin/mantisbase
#   --build           Build mantisbase first
#   -h, --help        This message
#
# Default windows match hub planning. Use --quick to verify the tooling.
# This is a nightly / lab job, not a pull-request gate.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

WARMUP=60
DURATION=180
REPEATS=3
QUICK=0
ONLY=""
OUT_DIR="${REPO_ROOT}/bench-results"
BUILD_DIR=""
DO_BUILD=0

SCENARIOS=(
    idle
    read_50
    read_200
    write_20
    write_100
    sse_100
    sse_500
    sse_1024
    sse_write_200_20
    login_20
    upload_5mb
    wide_json
)

usage() {
    sed -n '2,/^#$/p' "${BASH_SOURCE[0]}" | sed 's/^# \?//'
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --warmup) WARMUP="$2"; shift 2 ;;
        --duration) DURATION="$2"; shift 2 ;;
        --repeats) REPEATS="$2"; shift 2 ;;
        --quick) QUICK=1; shift ;;
        --only) ONLY="$2"; shift 2 ;;
        --out-dir) OUT_DIR="$2"; shift 2 ;;
        --build-dir) BUILD_DIR="$2"; shift 2 ;;
        --build) DO_BUILD=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

if [[ "${QUICK}" == "1" ]]; then
    WARMUP=2
    DURATION=5
    REPEATS=1
fi

if [[ -n "${ONLY}" ]]; then
    IFS=',' read -r -a SCENARIOS <<< "${ONLY}"
fi

if [[ -z "${BUILD_DIR}" ]]; then
    for cand in "${REPO_ROOT}/cmake-build-release" \
                "${REPO_ROOT}/cmake-build-relwithdebinfo" \
                "${REPO_ROOT}/build" \
                "${REPO_ROOT}/cmake-build-debug"; do
        if [[ -x "${cand}/bin/mantisbase" ]]; then
            BUILD_DIR="${cand}"
            break
        fi
    done
fi

if [[ "${DO_BUILD}" == "1" ]]; then
    if [[ -z "${BUILD_DIR}" ]]; then
        echo "error: --build needs --build-dir (no configured build dir found)" >&2
        exit 2
    fi
    cmake --build "${BUILD_DIR}" --target mantisbase_app -j"$(nproc)"
fi

BIN="${BUILD_DIR:-<unset>}/bin/mantisbase"
if [[ ! -x "${BIN}" ]]; then
    echo "error: mantisbase not found at ${BIN}" >&2
    echo "hint: cmake --build <dir> --target mantisbase_app" >&2
    exit 2
fi

if ! command -v python3 >/dev/null 2>&1; then
    echo "error: python3 is required for hub sampling" >&2
    exit 2
fi

if [[ "$(uname -s)" != "Linux" ]]; then
    echo "error: RSS/CPU sampling currently requires Linux /proc" >&2
    exit 2
fi

# 1024 SSE clients plus the load generator need more than the 1024 default.
ulimit -Sn unlimited || ulimit -Sn 65536 || true

TS="$(date +%Y%m%d_%H%M%S)"
RUN_DIR="${OUT_DIR}/hub_${TS}"
mkdir -p "${RUN_DIR}"

WORK="$(mktemp -d "${TMPDIR:-/tmp}/mantisbase_hub_XXXXXX")"
DATA_DIR="${WORK}/data"
PUBLIC_DIR="${WORK}/public"
SCRIPTS_DIR="${WORK}/scripts"
mkdir -p "${DATA_DIR}" "${PUBLIC_DIR}" "${SCRIPTS_DIR}"

PORT="$(python3 - <<'PY'
import socket
s = socket.socket()
s.bind(("127.0.0.1", 0))
print(s.getsockname()[1])
s.close()
PY
)"

SERVER_PID=""
SAMPLER_PID=""

cleanup() {
    if [[ -n "${SAMPLER_PID}" ]] && kill -0 "${SAMPLER_PID}" 2>/dev/null; then
        kill -TERM "${SAMPLER_PID}" 2>/dev/null || true
        wait "${SAMPLER_PID}" 2>/dev/null || true
    fi
    if [[ -n "${SERVER_PID}" ]] && kill -0 "${SERVER_PID}" 2>/dev/null; then
        kill -TERM "${SERVER_PID}" 2>/dev/null || true
        wait "${SERVER_PID}" 2>/dev/null || true
    fi
    rm -rf "${WORK}"
}
trap cleanup EXIT

export MB_JWT_SECRET="${MB_JWT_SECRET:-mantisbase-hub-bench-jwt-secret-do-not-use}"
export MB_DISABLE_RATE_LIMIT=1
export MB_DISABLE_ADMIN_ON_FIRST_BOOT=1
export MB_SKIP_ADMIN_SETUP=1
export MB_METRICS=1
export MB_LOG_LEVEL="${MB_LOG_LEVEL:-warn}"

echo "binary  : ${BIN}"
echo "out-dir : ${RUN_DIR}"
echo "windows : warmup ${WARMUP}s, measure ${DURATION}s, repeats ${REPEATS}"
echo "port    : ${PORT}"

"${BIN}" --data-dir "${DATA_DIR}" --public-dir "${PUBLIC_DIR}" \
    --scripts-dir "${SCRIPTS_DIR}" --no-automigrate \
    admins --add benchadmin@test.com bench_password_123 >/dev/null

"${BIN}" --data-dir "${DATA_DIR}" --public-dir "${PUBLIC_DIR}" \
    --scripts-dir "${SCRIPTS_DIR}" --no-automigrate \
    serve --host 127.0.0.1 --port "${PORT}" --skip-admin-setup --metrics \
    > "${RUN_DIR}/server.log" 2>&1 &
SERVER_PID=$!

BASE_URL="http://127.0.0.1:${PORT}"
SETUP_JSON="$(python3 "${SCRIPT_DIR}/hub_load.py" --base-url "${BASE_URL}" --setup)"
TOKEN="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1]).get("admin_token",""))' "${SETUP_JSON}")"

if [[ -z "${TOKEN}" ]]; then
    echo "error: hub setup failed: ${SETUP_JSON}" >&2
    echo "see ${RUN_DIR}/server.log" >&2
    exit 1
fi

RESULTS_JSON="${RUN_DIR}/summary.json"
python3 - "${RESULTS_JSON}" <<'PY'
import json, sys
from pathlib import Path
Path(sys.argv[1]).write_text(json.dumps({"scenarios": []}, indent=2) + "\n")
PY

start_sampler() {
    local csv="$1"
    local summary="$2"
    python3 "${SCRIPT_DIR}/sample_proc.py" \
        --pid "${SERVER_PID}" \
        --csv "${csv}" \
        --json "${summary}" \
        --data-dir "${DATA_DIR}" \
        --interval 1 &
    SAMPLER_PID=$!
}

stop_sampler() {
    if [[ -n "${SAMPLER_PID}" ]] && kill -0 "${SAMPLER_PID}" 2>/dev/null; then
        kill -TERM "${SAMPLER_PID}" 2>/dev/null || true
        wait "${SAMPLER_PID}" 2>/dev/null || true
    fi
    SAMPLER_PID=""
}

append_result() {
    local scenario="$1"
    local repeat="$2"
    local load_json="$3"
    local resource_json="$4"
    python3 - "${RESULTS_JSON}" "${scenario}" "${repeat}" "${load_json}" "${resource_json}" <<'PY'
import json, sys
from pathlib import Path
summary_path, scenario, repeat, load_path, resource_path = sys.argv[1:]
summary = json.loads(Path(summary_path).read_text())
load = json.loads(Path(load_path).read_text())
resources = json.loads(Path(resource_path).read_text()) if Path(resource_path).exists() else {}
summary["scenarios"].append({
    "scenario": scenario,
    "repeat": int(repeat),
    "load": load,
    "resources": resources,
})
Path(summary_path).write_text(json.dumps(summary, indent=2) + "\n")
PY
}

for scenario in "${SCENARIOS[@]}"; do
    for ((rep = 1; rep <= REPEATS; rep++)); do
        stem="${scenario}_r${rep}"
        echo "--- ${scenario} repeat ${rep}/${REPEATS}"
        python3 "${SCRIPT_DIR}/hub_load.py" \
            --base-url "${BASE_URL}" --token "${TOKEN}" \
            --scenario "${scenario}" --duration "${WARMUP}" \
            > "${RUN_DIR}/${stem}.warmup.json"

        start_sampler "${RUN_DIR}/${stem}.csv" "${RUN_DIR}/${stem}.resources.json"
        python3 "${SCRIPT_DIR}/hub_load.py" \
            --base-url "${BASE_URL}" --token "${TOKEN}" \
            --scenario "${scenario}" --duration "${DURATION}" \
            > "${RUN_DIR}/${stem}.load.json"
        stop_sampler
        append_result "${scenario}" "${rep}" \
            "${RUN_DIR}/${stem}.load.json" \
            "${RUN_DIR}/${stem}.resources.json"

        python3 - "${RUN_DIR}/${stem}.load.json" "${RUN_DIR}/${stem}.resources.json" <<'PY'
import json, sys
from pathlib import Path
load = json.loads(Path(sys.argv[1]).read_text())
res = json.loads(Path(sys.argv[2]).read_text()) if Path(sys.argv[2]).exists() else {}
sse = load.get("sse_connected")
extra = f"  sse={sse}/{load.get('sse_requested')}" if sse is not None else ""
print(
    f"    rss_max={res.get('rss_kb_max', 0)} KiB  "
    f"hwm={res.get('hwm_kb', 0)} KiB  "
    f"cpu_avg={res.get('millicores_avg', 0)}m  "
    f"cpu_p95={res.get('millicores_p95', 0)}m  "
    f"ok={load.get('ok', load.get('write_ok', ''))}{extra}"
)
PY
    done
done

echo
echo "wrote hub samples to ${RUN_DIR}"
python3 - "${RESULTS_JSON}" <<'PY'
import json, sys
from pathlib import Path
data = json.loads(Path(sys.argv[1]).read_text())
print(f"{'scenario':<18} {'rep':>3}  {'rss max KiB':>11}  {'cpu avg m':>9}  {'cpu p95 m':>9}  notes")
for row in data.get("scenarios", []):
    res = row.get("resources", {})
    load = row.get("load", {})
    notes = []
    if "sse_connected" in load:
        notes.append(f"sse {load.get('sse_connected')}/{load.get('sse_requested')}")
    if "achieved_rps" in load:
        notes.append(f"rps {load.get('achieved_rps')}")
    print(
        f"{row['scenario']:<18} {row['repeat']:>3}  "
        f"{res.get('rss_kb_max', 0):>11}  "
        f"{res.get('millicores_avg', 0):>9}  "
        f"{res.get('millicores_p95', 0):>9}  "
        f"{' '.join(notes)}"
    )
PY
