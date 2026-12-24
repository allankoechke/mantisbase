#!/usr/bin/env bash
# Create a user channel, listen on SSE, and publish one JSON payload.
set -euo pipefail

BASE_URL="${BASE_URL:-http://localhost:7070}"
TOKEN="${USER_TOKEN:-${ADMIN_TOKEN:-}}"
CHANNEL="${CHANNEL:-room}"

if [[ -z "$TOKEN" ]]; then
  echo "Set USER_TOKEN or ADMIN_TOKEN to an authenticated JWT." >&2
  exit 1
fi

echo "Creating channel ${CHANNEL}..."
curl -sS -X POST "$BASE_URL/api/v1/realtime/channels" \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d "{\"name\":\"$CHANNEL\",\"publish\":\"auth\",\"subscribe\":\"public\"}"
echo

echo "Listening on ch:${CHANNEL} (Ctrl+C to stop)..."
curl -N -sS "$BASE_URL/api/v1/realtime?topics=ch:${CHANNEL}" &
SSE_PID=$!
trap 'kill "$SSE_PID" 2>/dev/null || true' EXIT
sleep 1

echo "Publishing..."
curl -sS -X POST "$BASE_URL/api/v1/realtime/channels/${CHANNEL}" \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"data":{"text":"hello from channel"}}'
echo
sleep 1
