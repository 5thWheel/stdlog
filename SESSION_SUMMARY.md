# stdlog: changes from the Claude Code session, 26 Nov – 1 Dec 2026

All of this is committed on branch `fmt-no-fs`. Sections 1 and 2 were source code I gave in chat on 26 Nov, which you applied and committed yourself. Section 3 is a direct edit on 30 Nov.

| Commit | Date | Section |
|---|---|---|
| `a807635` `[REV] Refactored to link to fmt (not header only) and use fmt memory buffer` | 26 Nov | 1 |
| `74b8c94` `[REV] Replace std::filesystem fn with std libc calls` | 26 Nov | 2 |
| `f5bc24a` `[FIX] Use fsx instead of std::filesystem` | 30 Nov | 3 |

---

## 1. One non-template `vlog()`, and fmt linked as a library

### Purpose
Reduce the binary size of apps that log, such as scd41, whose `app` binary was 325 KB.
- **fmt compiled in full:** `FMT_HEADER_ONLY` compiled all of fmt into every app.
- **Template bloat:** each logging call created its own instance of the variadic template, with the formatting code inlined.

### Implementation (`include/stdlog/logger.hpp`, `CMakeLists.txt`)
- **`FMT_HEADER_ONLY` removed:** the library now links the compiled fmt library.
- **A single non-template function does the work:** `vlog(LogLevel level, file, function, line, fmt::string_view format_str, fmt::format_args args)`. It formats into an `fmt::memory_buffer`, which keeps 500 bytes on the stack and allocates only for longer lines, using `fmt::vformat_to`.
- **The variadic template** only packs its arguments with `fmt::make_format_args(args...)` and calls `vlog`, so each call site compiles to a small argument array and one call.

---

## 2. `std::filesystem` replaced by `fsx.hpp`

### Purpose
`std::filesystem` adds a lot of code on the OM2 toolchain, and stdlog only needs a few path operations.

### Implementation
- **New `include/stdlog/fsx.hpp`:** small replacements built on `access`, `stat`, `strrchr` and `mkdir`.
  - `exists`, `is_directory`, `filename`, `root_length`, `is_absolute`, `join`, `create_directories`.
  - Windows is handled with `#ifdef` (`_access`, `_mkdir`, `\` as the separator).
- **`logger.hpp`:** the `<filesystem>` include and the `fs` alias were commented out. Creating the log directory now calls `fsx::create_directories(...)`, and a failure is reported with `strerror(errno)`.
- **`advanced_example.cpp`** was updated to match.
- **Limitations** discussed at the time:
  - Paths on Windows use the ANSI code page.
  - Windows paths are limited to `MAX_PATH`.
  - `join` follows simplified rules: an absolute right-hand side replaces the left.

---

## 3. `fsx` moved into `namespace stdlog::fsx`

### Purpose
scd41 includes both `stdlog/fsx.hpp` and `Settings/fsx.hpp`. Both defined the same inline functions in a top-level `fsx` namespace, which gives redefinition errors in any file that includes both.

### Implementation
- **`include/stdlog/fsx.hpp`:** `namespace fsx {` became `namespace stdlog::fsx {`, with a comment explaining why.
- **`include/stdlog/logger.hpp`:** the call is fully qualified as `::stdlog::fsx::create_directories(...)`.
- **Line endings:** the files' CRLF line endings were kept.

### Verification
scd41, which includes both `stdlog/fsx.hpp` and `Settings/fsx.hpp`, compiled after the change.
