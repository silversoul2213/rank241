#!/bin/sh
set -eu
python=$1
case "$(uname -s)-$(uname -m)" in
    Darwin-arm64) lock=bench/macos-arm64.lock ;;
    Linux-x86_64) lock=bench/linux-x86_64.lock ;;
    *) printf '%s\n' 'The embedding lock supports Apple arm64 and Linux x86_64. Synthetic runs use core setup.' >&2; exit 2 ;;
esac
"$python" -m venv .venv-bench
.venv-bench/bin/python -m pip install --require-hashes --only-binary=:all: -r "$lock"
