#!/bin/sh
set -eu

mode=$1
cmake=$2
ctest=$3
if [ "$mode" = auto ]; then
    mode=local
    if [ "$(uname -s)" = Darwin ]; then
        os_major=$(sw_vers -productVersion | cut -d. -f1)
        if [ "$os_major" -ge 26 ]; then
            mode=container
        fi
    fi
fi

case "$mode" in
    local)
        "$cmake" --preset sanitize
        "$cmake" --build --preset sanitize --parallel 2
        "$ctest" --preset sanitize
        ;;
    container)
        image=rank241-native:clang18
        if ! docker image inspect "$image" >/dev/null 2>&1; then
            docker build --tag "$image" - <<'DOCKER'
FROM ubuntu:24.04@sha256:541f4bc68ba6724c7bbf055e3f8e9fd1be134f690a5521a22e7904249ed82f09
RUN apt-get update && apt-get install -y --no-install-recommends cmake g++ make clang-18 libclang-rt-18-dev && rm -rf /var/lib/apt/lists/*
DOCKER
        fi
        mkdir -p artifacts/linux-clang-sanitize
        docker run --rm --network none -v "$PWD:/src:ro" -v "$PWD/artifacts/linux-clang-sanitize:/build" "$image" sh -c '
            set -eu
            clang++-18 --version | head -1
            cmake -S /src -B /build -DCMAKE_BUILD_TYPE=Debug \
                -DCMAKE_CXX_COMPILER=clang++-18 \
                -DRANK241_SANITIZE=ON -DRANK241_GRAPH_INVARIANTS=ON
            cmake --build /build --parallel 2
            ASAN_OPTIONS=detect_stack_use_after_return=1 ctest --test-dir /build --output-on-failure
        '
        ;;
    *)
        printf '%s\n' 'Use SANITIZER=auto, local or container.' >&2
        exit 2
        ;;
esac
