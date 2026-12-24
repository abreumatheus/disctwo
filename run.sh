#!/bin/sh
# Usage: ./run.sh [exe-dir]   Runs a built benchmark in the timing simulator, with a per-function profile.
D=${1:-build/bench}; shift
cd "$(dirname "$0")" && docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/w" -w /w disctwo-cc build/sim $D/bench.exe -p $D/syms "$@"
