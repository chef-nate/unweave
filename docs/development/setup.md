# Development setup

## Native build

Run from the repository root. Use CMake 3.24 or newer, Ninja, and Clang with
a C++23 standard library with `std::expected` and the .NET SDK described below. On Arch Linux the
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
Pass `-DBUILD_TESTING=OFF` at configure time to omit tests. Use `-DUNWEAVE_BUILD_ASSET=OFF` to omit the asset library, CLI and .NET requirement. Windows and macOS builds remain unverified.

## Dashboard preview

On a fresh configure, the dashboard defaults to the same setting as
`UNWEAVE_BUILD_ASSET`. Use `-DUNWEAVE_BUILD_DASHBOARD=OFF` for headless builds.
CMake fetches the pinned FTXUI 6.1.9 archive and verifies its SHA-256 on
first use. For an offline build, set `FETCHCONTENT_SOURCE_DIR_FTXUI` to
the absolute path of an unpacked copy of that release.

To build and launch the dashboard with the normal Debug preset, run

```sh
cmake --preset clang-debug
cmake --build --preset clang-debug --target unweave-dashboard dashboard_checks
ctest --preset clang-debug -R dashboard_controls
build/clang-debug/apps/dashboard/unweave-dashboard
```

For a preview without .NET or game data, append
`-DUNWEAVE_BUILD_ASSET=OFF -DUNWEAVE_BUILD_DASHBOARD=ON` to the configure
command. CMake caches these options. Configure again with
`-DUNWEAVE_BUILD_ASSET=ON` to restore the asset targets.

Use a UTF-8 terminal with true colour for the Slate palette. The minimum
is 80 columns by 24 rows. Below that size the preview waits for a resize.

**All pages show deterministic sample data.** The dashboard opens no
asset session and writes no files. The initial shader view shows 28 of 97
illustrative issues. Clear the filters to see the other causes.

Click a view, component, rule, sortable column header or footer shortcut
to use it directly. Every panel accepts click focus, including
read-only summaries and timelines. A blue outline and title marker show
focus. Hovering gently lightens a panel’s border without moving focus.
After clicking a Shader view tab, press Right or Enter to focus its content.
The wheel acts on the list under the pointer. Click outside a dialog to cancel it. The bottom-right
`? Keys` opens the shortcut guide.

The grey ticks on the extraction and material timelines mark phase ends.
Each label below a tick is elapsed time since the start of that stage.
The legend shows individual durations. At narrow widths, the scale omits
endpoints that would overlap a boundary label. The total remains above
the timeline.

| Where | Keys | Action |
| --- | --- | --- |
| Navigation | `1` to `5`, `v`, ↑ ↓ | Open Overview, Assets, Shaders, Materials or Package. Focus Views with `v` and change pages with the arrows. |
| Focus | ← →, Ctrl+↑, Ctrl+↓ | Move between columns or between panes in the same column. Use Tab and Shift+Tab to cycle interactive panes. |
| Selection | ↑ ↓, Enter | Select within the focused list and activate the selection. On Overview, focus Pipeline to open a stage. On Assets, select a component to narrow its events. |
| Summaries | Enter, `/`, `c` | From Views, Enter focuses Pipeline on Overview, Components on Assets or opens Issues on Shaders. Filter diagnostics with `/` and clear with `c`. |
| Shader summary and issues | `s`, Shift+S | Cycle sort column or reverse direction. The summary sorts causes by name or record count. Press Enter on a cause to review a draft filter without discarding other rules. |
| Issues | `i`, ↑ ↓, PgUp, PgDn, Home, End | Open the table from any page and move through the results. Click a column header again to reverse the sort. |
| Inspector | Enter, `d`, Esc | Toggle details from the table or click a row to inspect it. Esc closes details, then returns to the shader summary. |
| Filters | `f`, ↑ ↓, Enter, `+`, Delete | Focus and select a rule, edit it, add a rule or remove the selected rule. |
| Matching | `m`, `/`, `c` | Switch All/Any, search within matching records or clear rules and search together. |
| Rule editor | Tab, ← →, ↑ ↓, Space | Move between field, operator and values. Change field or operator with ← →. Choose categorical values with ↑ ↓ and toggle with Space. Type numbers or text directly in the value field. |
| Editing | Enter, Esc | Apply or cancel the draft. |
| Export preview | `e`, ← →, Esc | Review the matching count and sort order, switch CSV/JSON or dismiss. Writing requires live diagnostics. |
| Help and exit | `?`, `q`, Ctrl+C | Open help, quit while browsing or exit from any mode. |

## Managed build

Install a stable .NET 10 SDK in the 10.0.1xx feature band as selected by
`global.json`. CMake locates the SDK host pack and builds the bridge with locked NuGet dependencies. The first restore may need network access. To build the managed project independently, run

```sh
dotnet build libs/cue4parse-bridge
```

## Local discovery

Supply absolute paths to a Windows cook stored locally and a trusted native
Oodle library built for the host. Use the directory directly containing the
PAKs, UTOCs and UCAS files, including the global pair. The key file contains
64 hexadecimal digits with an optional `0x` prefix. Keep it outside Git.

```sh
export UNWEAVE_CONTAINERS="$PWD/local-assets/valorant/Paks"
export UNWEAVE_KEY=/path/to/key-file
export UNWEAVE_MAPPINGS=/path/to/matching.usmap
export UNWEAVE_OODLE=/path/to/liboodle-data-shared.so

cmake --preset clang-release
cmake --build --preset clang-release
build/clang-release/apps/extract/unweave-extract "$UNWEAVE_CONTAINERS" "$UNWEAVE_KEY" "$UNWEAVE_MAPPINGS" "$UNWEAVE_OODLE"
ctest --preset clang-release
```

An optional fifth argument supplies a local zlib-ng library. Set `UNWEAVE_ZLIB`
for the same option in CTest. Keep codec paths stable across sessions in one
process. The CLI uses positional paths. The test reads the environment and
skips the snapshot check when `UNWEAVE_CONTAINERS` is unset.

The `valorant_13_11` test expects the complete 13.11.00.6022148 snapshot.
It exercises targeted reads before discovery on two independent opens,
including BasaltB's cross-container parent and an Ascent component.
It also compares package IDs and origins.
Discovery reports physical package entries and unique game map paths,
including streamed sublevels. A successful scan checks that mappings parse.
Verifying that they match individual exports requires object reads.

For targeted reads, call `Session::read` on the open C++ session. The
following paths select progressively narrower scopes.

| Input | Result |
| --- | --- |
| `ShooterGame/Content/Maps/Ascent/Ascent.umap` or `/Game/Maps/Ascent/Ascent` | Package metadata |
| `/Game/Maps/Ascent/Ascent.Ascent` | World export and its persistent level reference |
| `/Game/Maps/Ascent/Ascent.Ascent:PersistentLevel` | Level export |

Use `Session::read_scene("/Game/Maps/Ascent/Ascent.Ascent")` for the
persistent level and its stream links. Pass `Scope::referenced` as the
second argument to follow every serialized stream. Read `Level::issues`
before relying on a partial scene. The `ascent_scene` test exercises both
scopes with the same local inputs and checks results after session close.
See [Ascent scene traversal](../research/interop.md#ascent-scene-traversal).

For the optional [full map cohort](../research/interop.md#full-map-cohort),
use the same environment after the Release build. This command runs two
passes in one session, prints per-world checks and timings to the terminal
and uses Linux `/proc/self/status` for RSS. It runs separately from CTest.
Six skeletal attachment diagnostics are expected for this snapshot.

```sh
build/clang-release/tests/asset_discovery cohort
```

The host currently loads its bridge from the configured build directory.
Keep that directory in place when running the executable. See the
[hosting and discovery results](../research/interop.md#linux-discovery-results).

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
