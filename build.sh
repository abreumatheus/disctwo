#!/bin/sh
# Usage: ./build.sh [make args]   Builds everything inside a small Debian container.
cd "$(dirname "$0")" && docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/w" -w /w disctwo-cc make -j8 --no-print-directory "$@"
