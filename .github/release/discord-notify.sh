#!/usr/bin/env bash
# Post one release's changelog to Discord through a webhook.
#
#   DISCORD_RELEASE_WEBHOOK=... .github/release/discord-notify.sh v1.2.0 CHANGELOG.md
#
# Environment:
#   DISCORD_RELEASE_WEBHOOK  Webhook URL. Unset or empty: skip and exit 0.
#   PRERELEASE               "true" for a pre-release (default "false").
#   CHANNEL                  alpha, beta, or rc. Only used for a pre-release.

set -euo pipefail

if [[ $# -ne 2 ]]; then
    echo "usage: discord-notify.sh <tag> <changelog-file>" >&2
    exit 1
fi

tag="$1"
changelog="$2"
repo="${GITHUB_REPOSITORY:-allankoechke/mantisbase}"
url="${GITHUB_SERVER_URL:-https://github.com}/${repo}/releases/tag/${tag}"

if [[ -z "${DISCORD_RELEASE_WEBHOOK:-}" ]]; then
    echo "DISCORD_RELEASE_WEBHOOK is not set; skip Discord notification."
    exit 0
fi

if [[ "${PRERELEASE:-false}" == "true" ]]; then
    case "${CHANNEL:-}" in
        alpha) label="Alpha pre-release" ;;
        beta) label="Beta pre-release" ;;
        rc) label="Release candidate" ;;
        *) label="Pre-release" ;;
    esac
    color=15844367 # gold
else
    label="Stable release"
    color=3066993 # green
fi

# Discord rejects an embed description over 4096 characters. Cut on a line
# boundary so links stay intact, and drop a heading left without any items.
payload=$(jq -n \
    --rawfile changelog "$changelog" \
    --arg tag "$tag" \
    --arg label "$label" \
    --arg url "$url" \
    --argjson color "$color" '
    def trim_end: sub("\\s+$"; "");
    def fit($max):
        if length <= $max then .
        else
            reduce split("\n")[] as $line ({text: "", full: false};
                if .full or ((.text + $line | length) + 1 > $max) then .full = true
                else .text += $line + "\n" end)
            | .text | trim_end | sub("(^|\\n)#+ [^\\n]*$"; "") | trim_end
        end;

    ($changelog | gsub("\r"; "") | trim_end) as $full
    | "\n\n[Release notes and downloads](\($url))" as $link
    | "\n\n*Changelog shortened. The release page has the full list.*" as $note
    | (4000 - ($link | length)) as $max
    | (if ($full | length) <= $max then $full
       else ($full | fit($max - ($note | length))) + $note end) as $body
    | {
        username: "MantisBase Releases",
        allowed_mentions: {parse: []},
        embeds: [{
            title: "MantisBase \($tag) (\($label))",
            url: $url,
            color: $color,
            description: ($body + $link)
        }]
    }')

# wait=true makes Discord report a rejected message instead of returning 204.
# curl retries timeouts, 429 (honoring Retry-After), and 5xx.
if ! response=$(curl --silent --show-error --fail-with-body \
    --max-time 30 --retry 3 \
    --url-query "wait=true" \
    --header "Content-Type: application/json" \
    --data-binary @- \
    "$DISCORD_RELEASE_WEBHOOK" <<< "$payload"); then
    echo "Discord rejected the post for ${tag}: ${response}" >&2
    exit 1
fi

echo "Posted ${tag} to Discord."
