# Design decisions

## 00 · Keep the native build independent

The C++ engine, CLI and native tests configure directly with CMake. The project-local Python environment provisions the grid oracle and, where needed, a CMake executable. The engine has no vector library dependency. The Release and sanitizer builds both disable fast-math and contraction to keep the scalar accumulation contract testable.

The grid oracle encodes integer-scaled squared distance as the primary key and public ID as the secondary key. It counts records that precede each target. The native experiment will sort by the explicit pair.
