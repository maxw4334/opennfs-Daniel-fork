#!/bin/bash
# Builds the Windows game for a release: every file of ours afresh, from sources that stay as they are meanwhile.
# Ninja goes by file times, so a header edited during a build can leave files compiled against its old contents; the
# result links, passes "no work to do" and crashes when run (build 66).
# Usage: tools/release/build_windows.sh [build directory]
set -euo pipefail
cd "$(dirname "$0")/../.."
build=${1:-build-win}
state() { find src lib/LibOpenNFS shaders CMakeLists.txt -type f -not -path '*/.git/*' -printf '%p %T@ %s\n' | sort | sha256sum; }
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then echo "Commit first: there are uncommitted changes" >&2; exit 1; fi
before=$(state)
cmake "$build" > /dev/null 2>&1
find "$build" -name '*.obj' \( -path '*OpenNFS*' -o -path '*/src/*' \) -not -path '*/_deps/*' -delete
ninja -C "$build" OpenNFS
if [ "$(state)" != "$before" ]; then echo "Sources changed during the build: run it again" >&2; exit 1; fi
ninja -C "$build" -n OpenNFS | grep -q "no work to do" || { echo "The build is not complete" >&2; exit 1; }
echo "Windows build complete: $(git rev-parse --short HEAD)"
