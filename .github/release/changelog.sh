#!/usr/bin/env bash
# Grouped changelog for one tag, printed to stdout.
#
# Uses the first-parent history since the previous matching baseline tag, so a
# merge and the commits inside that merge are not listed twice. A "Merge pull
# request #N" commit is shown as the pull request's own subject.
#
# Baseline selection (when CHANGELOG_FROM is unset):
#   - Stable tag (v1.2.0)       → previous stable release
#   - Pre-release (v1.2.0-rc.1) → previous pre-release
#
#   .github/release/changelog.sh v1.2.0
#   CHANGELOG_FROM=v1.2.0 CHANGELOG_TO=HEAD .github/release/changelog.sh

set -euo pipefail

repo="${GITHUB_REPOSITORY:-allankoechke/mantisbase}"
to="${CHANGELOG_TO:-${1:-${GITHUB_REF_NAME:-}}}"
from="${CHANGELOG_FROM:-}"

if [[ -z "$to" ]]; then
    echo "usage: changelog.sh <tag>" >&2
    exit 1
fi

is_stable_tag() {
    local version="${1#v}"
    [[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
}

is_prerelease_tag() {
    local version="${1#v}"
    [[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+-(alpha|beta|rc)\.[0-9]+$ ]]
}

# Nearest prior tag of the same class (stable vs pre-release), reachable from tip^.
previous_baseline_tag() {
    local tip="$1"
    local want_prerelease="$2"
    local tag

    while IFS= read -r tag; do
        [[ -z "$tag" || "$tag" == "$tip" ]] && continue
        if [[ "$want_prerelease" == "true" ]]; then
            if is_prerelease_tag "$tag"; then
                printf '%s\n' "$tag"
                return 0
            fi
        elif is_stable_tag "$tag"; then
            printf '%s\n' "$tag"
            return 0
        fi
    done < <(git tag --list 'v*' --sort=-version:refname --merged "${tip}^" 2>/dev/null)
    return 1
}

if [[ -z "$from" ]]; then
    if is_prerelease_tag "$to"; then
        from=$(previous_baseline_tag "$to" "true" || true)
    elif is_stable_tag "$to"; then
        from=$(previous_baseline_tag "$to" "false" || true)
    else
        # Non-standard v* tag: fall back to any previous v* tag.
        from=$(git describe --tags --abbrev=0 --match 'v*' "${to}^" 2>/dev/null || true)
    fi
fi

workdir=$(mktemp -d)
trap 'rm -rf "$workdir"' EXIT

section_for() {
    local prefix="$1"
    case "$prefix" in
        feat|feature) echo "Features" ;;
        fix|bug|hotfix|fixes|fixes\ *) echo "Fixes" ;;
        binding\ \[py\]|binding\ \[python\]|bindiing\ \[py\]) echo "Python bindings" ;;
        binding\ \[node\]) echo "Node.js bindings" ;;
        binding\ \[js\]|scripting) echo "Scripting" ;;
        docs|doc|docs\ *) echo "Documentation" ;;
        refactor) echo "Refactoring" ;;
        test|tests) echo "Tests" ;;
        ci|cmake|build) echo "Build and CI" ;;
        *) echo "Other" ;;
    esac
}

link_refs() {
    sed -E "s|#([0-9]+)|[#\1](https://github.com/${repo}/issues/\1)|g"
}

capitalize() {
    local text="$1"
    if [[ -z "$text" ]]; then
        return
    fi
    local first rest
    first=$(printf '%s' "${text:0:1}" | tr '[:lower:]' '[:upper:]')
    rest="${text:1}"
    printf '%s%s' "$first" "$rest"
}

append_item() {
    local section="$1"
    local line="$2"
    printf '%s\n' "$line" >> "${workdir}/${section}"
}

collect() {
    local range=()
    if [[ -n "$from" ]]; then
        range=("${from}..${to}")
    else
        range=(-1 "$to")
    fi

    local record hash subject prefix display section pr
    while IFS= read -r -d $'\x1e' record || [[ -n "$record" ]]; do
        record=${record#$'\n'}
        [[ -z "$record" ]] && continue
        hash=${record%%$'\x1f'*}
        subject=${record#*$'\x1f'}
        subject=${subject//$'\n'/ }
        [[ -z "$subject" ]] && continue

        if [[ "$subject" =~ ^Merge\ pull\ request\ #([0-9]+) ]]; then
            pr="${BASH_REMATCH[1]}"
            if git rev-parse -q --verify "${hash}^2" >/dev/null; then
                subject=$(git log -1 --pretty=%s "${hash}^2")
            fi
            if [[ "$subject" != *"#${pr}"* ]]; then
                subject="${subject} (#${pr})"
            fi
        elif [[ "$subject" =~ ^Merge[[:space:]] ]]; then
            continue
        fi

        prefix=$(printf '%s' "$subject" | sed -E 's/:.*//' | tr '[:upper:]' '[:lower:]' | sed -E 's/[[:space:]]+$//')
        section=$(section_for "$prefix")

        if [[ "$subject" =~ ^[A-Za-z][A-Za-z0-9_+[:space:]-]*(\[[^]]+\])?:[[:space:]]*(.+)$ ]]; then
            display="${BASH_REMATCH[2]}"
        else
            display="$subject"
        fi
        display=$(capitalize "$display")
        display=$(printf '%s' "$display" | link_refs)
        append_item "$section" "- ${display}"
    done < <(git log --first-parent --reverse --pretty=format:'%H%x1f%s%x1e' "${range[@]}")
}

collect

if [[ -n "$from" ]]; then
    printf 'Changes since [`%s`](https://github.com/%s/compare/%s...%s).\n\n' \
        "$from" "$repo" "$from" "$to"
else
    printf 'Changes in `%s`.\n\n' "$to"
fi

order=(
    "Features"
    "Fixes"
    "Scripting"
    "Python bindings"
    "Node.js bindings"
    "Documentation"
    "Refactoring"
    "Tests"
    "Build and CI"
    "Other"
)

wrote=0
for section in "${order[@]}"; do
    path="${workdir}/${section}"
    if [[ ! -s "$path" ]]; then
        continue
    fi
    printf '### %s\n\n' "$section"
    cat "$path"
    printf '\n'
    wrote=1
done

if [[ "$wrote" -eq 0 ]]; then
    printf 'No changes recorded.\n'
fi
