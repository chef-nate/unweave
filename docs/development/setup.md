# Development setup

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
[interop investigation](../research/interop.md) for the proposed first experiment.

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

## Documentation

From the repository root, sync the locked environment and start the local
[Zensical] preview. Open the URL printed by the server. Changes reload automatically.

```sh
uv sync --locked
uv run --locked zensical serve
```

For a clean build that treats warnings as errors, run

```sh
uv run --locked zensical build --clean --strict
```

Generated pages and the search index live in `site/`. Edit Markdown in `docs/`
and add new pages to the navigation in `zensical.toml`. Use relative links to
Markdown sources and fenced code blocks with language names. Use a
`mermaid` fence for diagrams. Search and Mermaid use Zensical's defaults.

[Zensical]: https://zensical.org/
