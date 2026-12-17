#!/usr/bin/env bash
# Download every binaryTarget in Package.swift and check its checksum.
#
# Fails when an artifact is missing, when its URL is outside NEXUS-RELEASE-ROOT,
# when its URL has a "." or ".." path segment (plain or %2e-encoded),
# or when `swift package compute-checksum` differs from the declared checksum.
#
# Nexus credentials come from NEXUS_CAPI_USER / NEXUS_CAPI_PASSWORD and are
# passed to curl through a temporary netrc file, never on the command line.
# Without them, curl falls back to ~/.netrc if it has an entry.
#
# Not wired into CI yet: the CI Nexus account can't read ios-release (HTTP 403,
# SRE-1492). Run it locally before merging a package update.
set -euo pipefail

cd "$(dirname "$0")/.."

die() {
  echo "error: $*" >&2
  exit 1
}

command -v curl >/dev/null || die "missing command: curl"
command -v python3 >/dev/null || die "missing command: python3"
[ -f NEXUS-RELEASE-ROOT ] || die "missing NEXUS-RELEASE-ROOT"
release_root="$(tr -d '[:space:]' < NEXUS-RELEASE-ROOT)"
[ -n "$release_root" ] || die "NEXUS-RELEASE-ROOT is empty"

work_dir="$(mktemp -d)"
trap 'rm -rf "$work_dir"' EXIT

netrc_args=(--netrc-optional)
if [ -n "${NEXUS_CAPI_USER:-}" ] || [ -n "${NEXUS_CAPI_PASSWORD:-}" ]; then
  [ -n "${NEXUS_CAPI_USER:-}" ] && [ -n "${NEXUS_CAPI_PASSWORD:-}" ] \
    || die "set both NEXUS_CAPI_USER and NEXUS_CAPI_PASSWORD"
  host="$(python3 -c 'import sys, urllib.parse; print(urllib.parse.urlsplit(sys.argv[1]).hostname)' "$release_root")"
  (
    umask 077
    printf 'machine %s login %s password %s\n' "$host" "$NEXUS_CAPI_USER" "$NEXUS_CAPI_PASSWORD" \
      > "$work_dir/netrc"
  )
  netrc_args=(--netrc-file "$work_dir/netrc")
fi

swift package dump-package > "$work_dir/package.json"
python3 - "$work_dir/package.json" > "$work_dir/targets.tsv" <<'EOF'
import json
import sys

with open(sys.argv[1]) as f:
    package = json.load(f)
for target in package["targets"]:
    if target["type"] != "binary":
        continue
    url = target.get("url") or ""
    checksum = target.get("checksum") or ""
    if not url or not checksum:
        sys.exit(f"binary target {target['name']} needs both url and checksum")
    print(f"{target['name']}\t{url}\t{checksum}")
EOF

count=0
failures=0
while IFS=$'\t' read -r name url expected; do
  count=$((count + 1))
  # A "." or ".." segment (also as %2e) could step outside the release root.
  if printf '%s\n' "$url" | grep -Eiq '/(\.|%2e){1,2}(/|[?#]|$)'; then
    echo "FAIL ${name}: URL has a dot path segment: ${url}" >&2
    failures=$((failures + 1))
    continue
  fi
  case "$url" in
    "$release_root"/*) ;;
    *)
      echo "FAIL ${name}: URL is not under ${release_root}: ${url}" >&2
      failures=$((failures + 1))
      continue
      ;;
  esac

  zip_file="$work_dir/${name}.zip"
  if ! curl --fail --silent --show-error --location --http1.1 \
      --connect-timeout 15 --max-time 600 \
      --retry 3 --retry-delay 10 \
      "${netrc_args[@]}" \
      --output "$zip_file" "$url" < /dev/null; then
    echo "FAIL ${name}: could not download ${url}" >&2
    failures=$((failures + 1))
    continue
  fi

  actual="$(swift package compute-checksum "$zip_file" < /dev/null)"
  if [ "$actual" = "$expected" ]; then
    echo "ok   ${name} ${actual}"
  else
    echo "FAIL ${name}: Package.swift has ${expected}, artifact is ${actual}" >&2
    failures=$((failures + 1))
  fi
  rm -f "$zip_file"
done < "$work_dir/targets.tsv"

[ "$count" -gt 0 ] || die "no binary targets in Package.swift"
if [ "$failures" -ne 0 ]; then
  die "${failures} of ${count} binary targets failed"
fi
echo "all ${count} binary target checksums match their artifacts"
