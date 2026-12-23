# Rank 241

Why did search return zero when 100 records matched?

Rank 241 is a C++20 experiment in filtered vector retrieval. It compares a global shortlist with exact search over eligible IDs, using an independent grid oracle to make the difference reproducible.

## Core setup

Use a C++20 compiler (Apple Clang 17 or the GCC on Ubuntu 24.04), GNU Make and CPython 3.12. The project uses CMake 3.31.6 and NumPy 2.2.6 in a local environment. The optional web workflow targets Node 20.20.0.

```sh
make doctor
make setup-core
make build
make fixtures
make test
make gate-0
```

Budget 250 MiB for the core environment, native builds and synthetic fixtures. Initial setup needs PyPI access and downloads about 55 MB of wheels. Once installed, native builds and the grid check work offline. To provision offline, first use `python3.12 -m pip download --require-hashes --only-binary=:all: -r tools/core.lock -d wheelhouse` on the target platform, then set `PIP_NO_INDEX=1 PIP_FIND_LINKS=wheelhouse` for `make setup-core`.

With system CMake 3.21 or newer, a native-only build works with `cmake --preset release` and `cmake --build --preset release`. The `sanitize` preset runs AddressSanitizer and UndefinedBehaviorSanitizer in Linux CI. Apple Clang 17 on the tested macOS 27 host hangs during AddressSanitizer startup. [LLVM issue](https://github.com/llvm/llvm-project/issues/200447)

See [status](STATUS.md), [design decisions](docs/decisions.md) and [references](docs/references.md).
