# Unweave

Unweave opens a local Valorant cook, enumerates packages and maps, and
extracts streamed scenes, static mesh placements, geometry, collision shapes,
lighting, texture data, material metadata and cooked shader resources.
Use [unweave-extract](docs/development/setup.md#local-discovery) or call the
[C++ asset library](libs/asset/include/unweave/asset.hpp) directly.

Decode a standalone SM6 vertex or pixel shader with
[unweave-shader](docs/development/setup.md#standalone-shader-decoding)
or the [C++ shader library](libs/shader/include/unweave/shader.hpp).
Use [integrated analysis](docs/development/setup.md#integrated-shader-analysis)
to inspect a map's SM6 programs, a shader hash or the full mounted cook.
Shader decoding requires LLVM 23. Extraction alone can be built with
`-DUNWEAVE_BUILD_SHADER=OFF`.

[Development setup, builds and tests](docs/development/setup.md) · [Documentation index](docs/index.md) · [Knowledge recovery](docs/research/legacy-knowledge-recovery.md)

The [architecture](docs/architecture/overview.md) and
[implementation roadmap](docs/development/roadmap.md) describe the agreed direction and milestone boundaries.

Try the [interactive dashboard](docs/development/setup.md#dashboard) to select and run a map.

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
| `apps/run` | Shared application execution, progress and timings |
| `apps/dashboard` | Interactive FTXUI dashboard |
| `apps/{extract,shader,pack}` | CLI entry points |
| `tests/` | Toolchain smoke test, unit, integration and regression tests, shared fixtures |
| `research/` | Isolated experiments, excluded from production dependencies |
| `docs/` | Technical notes and architectural decisions |
| `external/` | Reserved for third-party sources if needed |

Keep local game data in `local-assets/`, caches in `local-cache/` and
generated files in `out/` or `generated/`. Git ignores these directories.
