---
name: nbase-c-only
description: >-
  Enforces pure C11/C++17 development for nbase (engine, tools, docs generator,
  and tests). Always activate when working in the nbase repository.
---

# nbase: Strict C11 / C++17 Only Policy

## Core Rules
1. **No Python for new code, tools, generators, or tests.**
   - Write engine modules, CLI tools, and developer utilities (e.g., `tools/generate_docs.c`) in **ISO C11** (or C++17 where appropriate for the C++ wrapper).
   - Write new tests in **C11** (`tests/test_*.c` registered in `tests/test_main.c`) or **C++17** (`tests/test_cpp.cpp`).
2. **Zero external runtime dependencies.**
   - Rely only on the C11/C++17 standard library, POSIX/Win32 OS APIs, and project-internal headers (`src/nbase_json.h`, `src/nbase_updater.h`, etc.).
3. **Strict compiler warnings as errors.**
   - All C code must compile cleanly with `-std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror` on both Linux (`gcc`) and Windows x64 (`x86_64-w64-mingw32-gcc`).
4. **Documentation generation.**
   - Regenerate auto-generated reference docs with:
     ```bash
     gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror tools/generate_docs.c -o /tmp/generate_docs
     /tmp/generate_docs
     /tmp/generate_docs --check
     ```
   - Never reintroduce `scripts/generate_docs.py`.
5. **Cross-platform compatibility.**
   - Keep Linux and Windows x64 (MinGW-w64) building cleanly together; verify both before pushing.
