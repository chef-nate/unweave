# Unweave

A fresh implementation of Val-Viz-Lab. The current build verifies the toolchains.
There are no application commands or CUE4Parse dependencies yet.

## Native build

Run from the repository root. Use CMake 3.24 or newer, Ninja, and Clang with
a C++23 standard library that includes `std::byteswap`. On Arch Linux the
sanitizer preset also needs the Clang sanitizer runtimes (`compiler-rt`).

```sh
cmake --preset clang-debug
cmake --build --preset clang-debug
ctest --preset clang-debug
```

Use the same preset name for all three commands.

| Preset | Configuration |
| --- | --- |
| `clang-debug` | Debug |
| `clang-release` | Release |
| `clang-sanitize` | Debug with AddressSanitizer and UndefinedBehaviorSanitizer on non-Windows hosts |
| `gcc-debug` | Debug with GCC on Linux |

Each build has its own `build/<preset>/` directory and compilation database.
Pass `-DBUILD_TESTING=OFF` at configure time to omit tests. The smoke test
is currently the only native target. Windows and macOS builds remain unverified.

## Managed build

Install a stable .NET 10 SDK in the 10.0.1xx feature band as selected by
`global.json`. The first build may need NuGet access for framework references.

```sh
dotnet build libs/cue4parse-bridge
```

The C# class library builds independently of CMake. See the
[interop investigation](docs/interop.md) for the proposed first experiment.

## Python tooling

Use uv for Python 3.14 and all Python dependencies. Keep `.python-version`,
`pyproject.toml` and `uv.lock` in Git. Run these commands on a fresh checkout.

```sh
uv sync --locked
uv lock --check
uv run --locked python --version
uv run --locked pytest --version
```

Optional direnv activation uses the existing `.venv` on POSIX systems.
Review `.envrc` and run `direnv allow` after syncing if desired.
Use `uv add --dev` for new tooling and commit the updated manifest and lockfile together.
There are no Python tests yet.

## Repository layout

Native libraries will expose in-memory APIs. Add each library with its own
`add_library` target and register its directory with `add_subdirectory` as
sources arrive. Keep CLI entry points thin so callers can use libraries directly.

| Directory | Responsibility |
| --- | --- |
| `libs/cue4parse-bridge` | Minimal managed access to CUE4Parse |
| `libs/asset` | Extraction and native asset processing |
| `libs/shader` | Standalone compiled shader analysis and computational tracing |
| `libs/material` | Material resolution and shader resource binding |
| `libs/package` | Asset packaging and export |
| `apps/{extract,shader,pack}` | CLI entry points |
| `tests/` | Toolchain smoke test, unit, integration and regression tests, shared fixtures |
| `research/` | Isolated experiments, excluded from production dependencies |
| `docs/` | Technical notes and architectural decisions |
| `external/` | Reserved for third-party sources if needed |

Keep local game data in `local-assets/`, caches in `local-cache/` and
generated files in `out/` or `generated/`. Git ignores these directories.
