#!/usr/bin/env bash
# Downloads the pinned Slang compiler into the regenerable cache on Linux/macOS (CI or local builds).
# Cache location: $SEEDLAB_CACHE_DIR, else ~/.cache/seedlab (same layout as scripts/bootstrap.ps1).
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cache="${SEEDLAB_CACHE_DIR:-$HOME/.cache/seedlab}"
slang="2026.24.1"
sha="04a051226b190e7af430561c9e35a2b0545706d255a8b7da2efaf0708de52815"
url="https://github.com/shader-slang/slang/releases/download/v${slang}/slang-${slang}-linux-x86_64-glibc-2.28.tar.gz"

legacy="$root/tools/slang"
slang_dir="$cache/slang"
if [ -d "$legacy" ] && [ ! -d "$slang_dir" ]; then
    mkdir -p "$cache"
    mv "$legacy" "$slang_dir"
fi

if [ -x "$slang_dir/bin/slangc" ] && [ "$(cat "$slang_dir/VERSION" 2>/dev/null || true)" = "$slang" ]; then
    echo "Slang $slang already in $slang_dir"
    exit 0
fi

mkdir -p "$cache"
archive="$cache/slang-${slang}-linux.tar.gz"
echo "downloading Slang $slang ..."
curl -fsSL "$url" -o "$archive"
echo "$sha  $archive" | sha256sum -c -
rm -rf "$slang_dir"
mkdir -p "$slang_dir"
tar -xzf "$archive" -C "$slang_dir"
rm -f "$archive"
printf '%s' "$slang" > "$slang_dir/VERSION"
echo "Slang ready in $slang_dir"
