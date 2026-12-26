#!/usr/bin/env sh
# Downloads just the named files from a git repository, without the rest of it or its history.
#
# Usage: fetch_from_git.sh REPOSITORY_URL TARGET_DIR FILE [FILE ...]
set -e
url=$1
dir=$2
shift 2

try() {
  rm -rf "$dir"
  git clone -q --depth 1 --filter=blob:none --no-checkout "$url" "$dir" &&
    git -C "$dir" config core.autocrlf false &&
    printf '/%s\n' "$@" | git -C "$dir" sparse-checkout set --no-cone --stdin &&
    git -C "$dir" checkout -q
}

for attempt in 1 2 3 4 5; do
  if try "$@"; then
    for file in "$@"; do
      [ -f "$dir/$file" ] || { echo "not found in $url: $file" >&2; exit 1; }
    done
    exit 0
  fi
  echo "Download failed (attempt $attempt of 5)" >&2
  sleep $((attempt * 15))
done
exit 1
