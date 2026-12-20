# Development setup

## Native build

Run from the repository root. Use CMake 3.24 or newer, Ninja and Clang
with a C++23 standard library that supports `std::expected`. The asset
library also requires oneTBB, Git and the .NET SDK described below.
On Arch Linux the sanitizer preset needs the Clang sanitizer runtimes
(`compiler-rt`).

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

On Linux, run the native-only sanitizer checks with leak detection enabled
where the host allows thread inspection. Separate the tests that load CoreCLR
when checking address and undefined behaviour errors. LeakSanitizer reports
runtime and ICU allocations at process exit even for the failed-open test.

```sh
ctest --preset clang-sanitize -L 'unit|regression'
ASAN_OPTIONS=detect_leaks=0 ctest --preset clang-sanitize -L integration
```

Each build has its own `build/<preset>/` directory and compilation database.
Pass `-DBUILD_TESTING=OFF` at configure time to omit tests. Use `-DUNWEAVE_BUILD_ASSET=OFF` to omit the asset library, CLI and .NET requirement. Windows and macOS builds remain unverified.

To compile each interface header in isolation with its target's consumer requirements, run

```sh
cmake --preset clang-release -DCMAKE_VERIFY_INTERFACE_HEADER_SETS=ON
cmake --build --preset clang-release --target all_verify_interface_header_sets
```

## Standalone shader decoding

Shader decoding defaults on. Install LLVM 23 with development headers,
libraries, CMake config files and a C compiler for LLVM's configure checks.
The Linux reference is 23.1.7. Set `LLVM_DIR` to the directory containing
`LLVMConfig.cmake` if needed. Extraction alone can use
`-DUNWEAVE_BUILD_SHADER=OFF` without LLVM.

To build and test without .NET, game data or the dashboard, run

```sh
cmake --preset gcc-debug -DUNWEAVE_BUILD_ASSET=OFF -DUNWEAVE_BUILD_DASHBOARD=OFF
cmake --build --preset gcc-debug
ctest --preset gcc-debug
build/gcc-debug/apps/shader/unweave-shader /path/to/container.dxbc
```

The last command takes a complete DXBC container containing DXIL. It prints
the profile, entry, inputs, component roots, stream events, compute
operations, resource writes, discard predicates and gaps. Append
`--output ELEMENT ROW COLUMN` once per requested signature
component. Supply the DXIL element ID and zero-based relative row
and column. Use `--site N` to inspect a static resource write, stream
event, wave, shared access or barrier by instruction ordinal. This filters
the event listing and leaves whole-program diagnostics enabled. Node
numbers are local to that invocation. Exit status 0 means
decoded, 1 means the request failed and 2 means decoded with diagnostics. CMake
remembers the build options. Set both back to `ON` to restore the full build.

Link `unweave_shader`, include `<unweave/shader.hpp>` and call
`unweave::shader::analyse(bytes, options)`. The input is a read-only
`std::span<const uint8_t>`. Optional stage and shader model expectations
produce a distinct mismatch error. The returned `Analysis` owns the
container signature rows, bitcode and PSV ranges, feature flags, reflection
and a shared immutable `Program`. Ranges are byte locations in the original
container. All decoded records survive release of the input.

The supported profiles are single-entry SM6 vertex, pixel, geometry and
compute shaders with the known DXC native or legacy layouts. Geometry
currently supports triangle input and one triangle-strip stream.
Structural checks and LLVM verification
cover analysis inputs. Use trusted shader sources. Check
`Analysis::diagnostics` for missing or conflicting metadata. Only consistent
STAT names link to executable resources.

### Querying shader computations

Leave `Options::outputs` empty for all declared components. To select just
one, give its signature element ID, relative row and relative column. A
missing component returns `Failure::mismatch`. For example, inside a function
taking the container span `bytes` and returning `bool`, check the value and
coverage of the first VS or PS component of element 0 with

```cpp
using namespace unweave::shader;
Component selected[] = {{0, 0, 0}};
auto result = analyse(bytes, {.outputs = selected});
if (!result)
    return false;
const auto& graph = result->program->graph;
const auto& root = graph.outputs.front();
return graph.slice(root.value).complete() && graph.slice(root.visible).complete();
```

A complete trace can depend on runtime data or describe a component that
is never written. Inspect `Output::value` for the last value at normal
exits, `written` for write coverage, and `visible` for write coverage after
discard. Each discard has a predicate, a guard and their conjunction.
`Graph::discarded` combines effective kills. A conditional write can leave
an explicit `unwritten` alternative. The graph retains matching individual
writes, all reachable samples and reads, and discard sites even with a
narrow selection.

### Geometry and compute effects

Use `graph.slice(event.node)` for one entry of `graph.streams` or
`graph.stores`. Include the execution guard, as the default slice does.
Check `graph.returned` for unknown effects or continuation gaps. A GS or CS
program with no known observable sites is reported as incomplete. A static
site can run many times or never. Traverse [control flow](#following-control-flow)
for the actual sequence. Results belong to a specific invocation and visit.

- Geometry uses `Program::geometry` for input primitive, topology, active
  streams, instance count and vertex limit. The last input operand identifies
  the vertex. An emit takes the stream and ordered value/write pairs for its
  `components` snapshot. Check the maximum over executed emissions. Each emit
  invalidates the output registers. A cut closes the current strip, as does
  return. Both event kinds preserve their original sites and stream numbers.
- Compute uses `Program::compute->threads` for group dimensions (x fastest)
  and `wave_size` for an explicit size constraint when present. Invocation
  nodes keep the exact system operation and axis where applicable. Wave
  operations use the active lanes at that visit. Supply participation, lane
  mapping and width at runtime. Check the source lane is active for a lane
  read. Group index alone does not identify a lane.
- Resource writes are `Access` records. Follow handle alternatives, view
  properties and the original address operands. Check byte alignment, mask,
  lane width, structured stride and any format conversion. Apply view-specific
  bounds rules. `Access::byte_offset` only resolves fixed linear addresses.
  The external root of an atomic is its indivisible update, including
  operation, address and operands. A consumed old value is a separate
  `previous` node with the event and candidate sources as children.
- Shared accesses name the object by `NodeId(node.index)`. Their first
  operand is an element index and `bits` on the access gives byte alignment.
  Shared stores and atomic adds have a second payload operand. A load's
  second child is a proven store or a `sources` node. Nonzero `sources.bits`
  gives a shared object's extent in elements. Initial contents are undefined.
  A zero extent identifies the candidate UAV writes across possibly overlapping
  views. A UAV load appends these sources to its address operands.
- Source lists are conservative and can be cyclic. Apply guards, addresses,
  invocation identity and ordering before choosing a writer. Mode 8 fences
  shared memory. Mode 9 additionally requires the group to rendezvous at
  the same dynamic barrier. A group sync guards continuation on paths
  executing it. `Requirements::convergence` marks a participation check.
  Atomics alone supply no general fence. `Issue::cross_invocation` identifies
  unproved values due to ordering, visibility or interference. A complete
  effect describes the update by one invocation. It does not predict the
  final contents of a resource after the dispatch.

### Following control flow

Start at `Graph::entry`. Follow `edges` by block and successor number.
A branch edge has the source guard and condition as operands. A switch
also carries its case value, or all excluded values on the default edge.
At a join choose the pair matching the actual incoming edge. A synthetic
final phi without a block chooses among return guards. `Block::returns`
identifies a normal return and `Graph::returned` describes its coverage.

For a supported natural loop, `Block::loop` identifies the innermost
loop and `Loop::parent` links to its enclosing loop. Both use `UINT32_MAX`
for absence. `graph.in_loop(block, loop)` includes descendants. A header
edge from outside starts a fresh frame, even on the second visit to its
parent. A latch edge back to the header continues that frame. An edge
from inside to outside exits the loop and can leave several levels at
once. `Loop::exiting` is a convenience for a unique exiting block and
equals `UINT32_MAX` when there are several. Inspect all crossing edges,
including their original successor numbers and switch cases.
`Kind::visit` refers to one arrival at its indexed block, with the
possible incoming edges as children. Never solve a cyclic guard as a
timeless boolean or combine different visits when choosing a phi.

- Read all phi operands from the actual predecessor's state before
  committing any of the new values. This applies to output definitions
  as well as instruction results. Follow operations in site order.
- `graph.events()` builds an ordered index on demand. Filter by block
  and revisit the same static sites on each execution. Read and sample
  events identify the original node. Private `lookup` and `definition`
  events also identify nodes. One indexed store has one event regardless
  of the number of candidate elements. Signature writes and discards index
  `graph.writes` and `graph.discards`. A resource write uses
  `graph.guard(id)`, including applicable prior kills. `Kind::occurred`
  accumulates the guarded discard predicate over visits up to the use.
- Evaluate the terminator on each visit. Use the values available on
  the taken exit edge. A nonzero header `trip_count` is the exact number
  of header visits per entry. `Loop::max_visits` is only an upper bound
  when nonzero. Neither rules out bypassing the loop. Without a proven
  count or bound, check termination separately. Exhausting an evaluation
  budget leaves the result unknown.
- Keep state per invocation and visit outside the graph. Do not memoize
  by node alone across visits. On reentry initialize header phis from
  the actual entering edge. Memory allocated at function entry persists
  until an executed definition replaces it. Irreducible cycles, missing
  or ambiguous latches and unsupported memory updates retain scoped gaps.

### Inspecting dependencies

A slice reports three independent facts. `complete()` means all demanded
symbolic dependencies were recovered. `requirements.inputs` and
`requirements.conditions` are bit masks from `Requirements`. The same
fields on a node describe its local contribution. A slice unions possible
requirements, including alternatives. Check the actual path before using a
value. A complete slice can require resources, a sample pattern or adjacent
pixel inputs. Undef, poison, unwritten and arithmetic preconditions are
distinct. These flags identify checks for a consumer, without evaluating
them or proving the shader free of undefined behaviour.

Use `graph.slice(root)` on an `Output` to visit all three roots together.
For just the input and validity masks, `graph.output_requirements()`
returns one entry per output in the same order. It shares work within
the call on acyclic graphs. Use the slice for issue and node identities.
Use `graph[id]` and `graph.operands(id)` at any retained node.
`graph.types[node.type]` gives the display name, numeric scalar category,
bit width and fixed lane count. Integer signedness follows the operation.
A scalarised vector instruction keeps its original lane count on the
instruction and its demanded lane on the node. For a dynamic insert, its
operands are the original lane, incoming scalar and runtime index. A
dynamic extract keeps its index and ordered vector operands. On native
layouts LLVM range analysis can mark proven unreachable lanes as unused.
`graph.slice(id)` visits dependencies once, including execution guards.
Pass `false` to follow only explicit operands. Phi choices still include
their edge guards. Slice issue indices refer to `Program::issues`. An
unsupported dependency can leave a sibling component complete.
`graph.uses()` builds the reverse index of explicit operands on demand,
including their positions. Keep per-material substitutions outside the
shared program, keyed by the program and the relevant node or use.

| Node | Ordered operands and interpretation |
| --- | --- |
| Instruction | Original operand order. Look up opcode and comparison predicate in `graph.instructions` by node index and precision in `Program::precision` by site. A proven local load points to its stored value. |
| DXIL math or input | The node retains the opcode separately. Input arguments are element ID, row, column and vertex axis. An omitted optional slot has kind `unused`. |
| Select or phi | Select has condition, true value, false value. Phi has alternating guard and value pairs. An edge retains source reachability, then test and case operands when applicable. |
| Sample | Texture handle, sampler handle, four coordinates, three offsets, then opcode-specific arguments. For SampleBias the final two are bias and clamp. TextureGather has two offsets followed by a channel. Projections 0–3 share the occurrence and 4 is status. |
| DXIL 75 | Multisampled texture handle and sample number. Project x or y from the external sample position. |
| DXIL 130 / 131 | Float to low-half bits or low-half bits to float, retaining the legacy conversion opcode. |
| Store | `graph.stores` indexes guarded resource writes, independent of output selection and discard. TextureStore takes the UAV handle, three coordinate slots, four values and mask. BufferStore uses two address slots. RawBufferStore adds alignment after the mask. AtomicBinOp takes the handle, operation, three address slots and operand. AtomicCompareExchange takes the handle, three address slots, comparison and replacement. |
| Handle | Descriptor index expression, or source handle for an annotation. Follow select and phi alternatives with their guards. Direct `Sample::texture` and `Sample::sampler` indices into `Program::handles` are independent and optional. |
| Read | Handle and ordered address operands. `Read::byte_offset(graph, lane)` returns a known byte location for an enabled lane. Dynamic indices stay in the graph. Typed element indices and texels require view information. |

A declared handle's `resource` indexes `Program::resources`. Absolute
register index and relative array offset are separate. Heap references stay
symbolic. For a select or phi of handles, read addressing is available when
the alternatives agree on the addressing mode and stride. Conflicts leave
the access and its alternatives in the graph with a local issue.

A trace preserves numerical operations without evaluating them.
Iteration, opaque call effects, UAV dependencies and uncertain memory
accesses can leave reachable issues. The tracer recognizes proven same-block native scalar
stack stores and nonescaping private i32 or float arrays of up to 4,096
elements. A `table` holds element values in subscript order. For a single
immutable snapshot, `graph.definitions[table.index + lane]` gives the last
store site or `UINT32_MAX` for a constant initializer. All stores in this
fast path are fixed, outside cycles and dominate every read.

A mutable stack table has `table.index == UINT32_MAX`. The initial table
contains undefined elements. A load or store's `NodeId(node.index)`
identifies this object across versions. A private `definition` takes the
payload, followed by the i32 subscript for a dynamic store. A fixed store
replaces just its `lane`. An `update` takes the indexed definition and
the prior lane value. Resolve the address once on that visit, check its
validity and choose the payload only for the addressed lane. Join lane
values by the same predecessor and simultaneous phi rules as registers.
A later fixed store can sever the earlier value dependency. Check address
validity on executed store events even if the payload is overwritten.
The builder limits mutable state to 65,536 element times edge or access
pairs per object. Unsupported aliases, mutable global state without a
snapshot and larger problems retain a memory issue.

A dynamic `lookup` takes the reaching table and i32 index. Preserve GEP sign
extension, address-space-zero index width (`graph.index_bits`), scaling
by four and `inbounds`, `nusw` and `nuw` promises before checking the
element extent. A possible invalid access carries a bounds requirement.
An out-of-extent constant subscript remains partial. A fixed lookup has
just the selected value as child, keeps its lane and refers back to the
original object by `NodeId(node.index)` without pulling in unrelated elements. Derivatives retain the DXIL opcode and source. Neighbouring pixel
values, sample indices, resource dimensions and texture gathers remain
runtime inputs or operations.

With extraction and local inputs enabled, run
`ctest --preset clang-release -R 'shader_|dxil_controls|ascent_analysis'` to include
StoneBrickWall VS/PS and SmRocks PS directly in decompressed groups.
See the [control identities and layout caveats](../research/dxil-tracing.md#real-program-checks).

## Integrated shader analysis

With [local inputs](#local-discovery) configured and both libraries built,
use the same request options in `unweave-extract` and `unweave-dashboard`.

```sh
build/clang-release/apps/extract/unweave-extract --workers 8 --map /Game/Maps/Ascent/Ascent
build/clang-release/apps/extract/unweave-extract --all-maps --until extract
build/clang-release/apps/extract/unweave-extract --shader 1615ACEF7A76E5A6E8A9C903DFBF26FA84FC4C0D
build/clang-release/apps/extract/unweave-extract --workers 8 --audit-sm6
```

Keep using `unweave-extract`. Remove the old `--shaders` flag. A map now
defaults to analysis in an integrated build and extraction in an asset-only
build. Use `--until extract` to preserve extraction alone or `--until shader`
to require analysis. The automatic budget is eight participants for analysis
and one for extraction. Override with `--workers 1` through `--workers 32`.
Texture inspection always ends at extraction. Options precede any cook paths.
Without a workload the CLI only discovers packages.

For callers reusing an open session, replace the extraction helper
`run_map(session, path)` with
`run(session, {.world = path, .until = Endpoint::extract})`.
Omit `.until` for Automatic. Supply a normalized object path from
`world_path`. The supplied session takes the place of the input paths.

`--all-maps` runs each primary map in order on one mount. Each map has
independent results, including repeated placements and its own executable
deduplication. Failures are reported and subsequent maps still run.
The CLI exits 2 on invalid arguments, 1 on a failed workload or map,
and 0 for completed runs including partial results. Check status and
diagnostics for gaps.

For a map ending at analysis, the runner analyses
all matching SM6 archive memberships from the extracted material hierarchy.
The member request selects every SM6 archive row matching a UE shader hash.
The explicit audit reads the entire mounted SM6 collection, including entries
unreferenced by a material. It also inventories storage in verified modules
and traces all four observed stages. Neither of the last two
requests reads a map. The full audit is outside CTest.

Each membership identifies a declaring resource, archive map and ordered
ordinal. Many memberships can reference one entry. Several entries can
share a single executable. Reflection counts refer to entries. Output,
discard and operation counts refer to unique programs. A complete component
has no reachable issue in its value, write or visibility slice.
`traces` counts components with runtime inputs and validity requirements
independently across both complete and partial slices. Bounds and termination
are overlapping subsets of the latter requirements. `traces.effects` counts
static resource stores, resource atomics, emits and cuts separately from
VS/PS components. Emitted component snapshots have their own count.
`cross_invocation` counts affected external sites once each. The per-cause
counts can overlap on the same component or effect.
Partial discard sites include both
predicate and guard dependencies. The combined discard check also covers
unknown effects in programs without explicit sites or outputs. A cause
counts program issues once per executable and container diagnostics once
per entry, including reused containers. STAT availability means it was
read. Check entry diagnostics for conflicting or incomplete information.
Worker times overlap. Group time
includes provider access, decompression and copying into native memory.

For downstream callers, link `unweave_run`, include `<unweave/run.hpp>` and
pass a `Request` with a world, `until = Endpoint::shader` and
`retain = true` to `unweave::run`. Supply a `member` hash or set `audit`
without a map to analyse independent shaders. All outputs are traced.
For `all_maps`, use the fourth argument to inspect each map synchronously.
The returned `items` keep per-map progress and errors after release.

- `Run::analysis.maps` indexes `Run::materials` by declaring path and resource
  ordinal and `Run::shaders->archives` by archive and map index. Each ordered
  member lists matching frozen slots. An absent mesh selects the root map.
  An absent pipeline selects the standalone list.
- `member.entry` indexes `analysis.entries`. That row identifies the catalog
  archive and shader index, actual group container, matching pipeline cache
  stages and optional program index. Its retained `wrapper` has member-relative
  byte ranges and bindings. Its `analysis` owns per-container signatures and
  reflection. Its graph is shared with `analysis.programs[index].computation`.
- Check `processed`, per-entry errors, diagnostics, program errors and
  `gaps`. Cancellation can leave unprocessed entries. Each gap lists affected
  components. Summary mode (the default) releases computations and keeps
  associations, counts and diagnostics. Both applications default to summary mode.
  Use `--retain` to measure retained memory during analysis. Full-cook retention can require many GiB.

See [the measured audit](../research/dxil-tracing.md#phase-2c-cook-audit)
for scope and remaining limitations.

## Dashboard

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

Use a UTF-8 terminal of at least 80 columns by 24 rows. Configure the
[local inputs](#local-discovery) before launching. Both executables accept
the environment or positional paths and an optional
`--map /Game/Maps/Ascent/Ascent` to run a world directly with all serialized streams.
A physical game map path from discovery also works.

With no workload, discovery opens a centred **Run setup** dialog.
Options such as `--workers 4 --until extract` preconfigure it. An explicit
workload starts immediately. Type to narrow the map list, then use ↑ ↓,
Home, End or Page Up/Down. Choose by exact package path. The list starts
with primary maps and labels sublevels and auxiliary worlds separately.
Press **F2** to cycle workloads, **F3** to select the map endpoint and
**F4** to cycle the worker count. Tab or Shift+Tab moves focus, and
← → changes a setting. Click the arrows or a map directly. A shader
member needs its 40-digit hash. A texture needs its export path and
optionally a mip ordinal. Press Enter to start or Escape to dismiss.

**M** reopens setup from a summary or results list. This runs discovery
first if needed. Lowercase **m** also opens setup outside lists.
**r** repeats the request, **x** cancels and **q** quits. Cancellation
waits for the current provider operation or native batch. Runs reopen
the cook and keep the discovered paths. For all maps use **[** and **]**
to cycle between the batch summary and individual reports, including
finished maps after cancellation. Provider access stays serial.

After extraction press **i** to browse real results on Assets. Use **/** to search, **s** to cycle the sort column, **S** to reverse, **+** to add a filter and **m** to switch between matching all or any rules. **d** opens the selected record. **e** writes the filtered rows in display order to a new `unweave-<timestamp>.csv` in the working directory. Escape returns to Assets. Mesh uses count placements, while material and texture uses count direct references. Archive and level rows are inventory entries. Component selection narrows counts and diagnostics. Repeated causes appear in the event list with a count before their individual messages.

During analysis open **3** for entry and program progress,
component coverage, timings and diagnostic events. Press **i** on Shaders
to browse archive entries. The same search, filtering, sorting, inspection
and CSV controls apply. Uses count selected map memberships. Search by
hash, profile or diagnostic text. Asset and shader filters are independent.
Material resolution and packaging remain unavailable.

Click a view, component or footer shortcut
to use it directly. Every panel accepts click focus, including
read-only summaries and timelines. A blue outline and title marker show
focus. Hovering gently lightens a panel’s border without moving focus.
The wheel acts on the list under the pointer. Click outside a dialog to cancel it. The bottom-right
`? Keys` opens the shortcut guide.

The grey ticks on the extraction timeline mark phase ends.
Each label below a tick is elapsed time since the start of that stage.
The legend shows individual durations. At narrow widths, the scale omits
endpoints that would overlap a boundary label. The total remains above
the timeline.

| Where | Keys | Action |
| --- | --- | --- |
| Navigation | `1` to `5`, `v`, ↑ ↓ | Open Overview, Assets, Shaders, Materials or Package. Focus Views with `v` and change pages with the arrows. |
| Focus | ← →, Ctrl+↑, Ctrl+↓ | Move between columns or between panes in the same column. Use Tab and Shift+Tab to cycle interactive panes. |
| Selection | ↑ ↓, Enter | Select within the focused list and activate the selection. On Overview, focus Pipeline to open a stage. On Assets, select a component to narrow its events. |
| Summaries | Enter, `/`, `c` | From Views, Enter focuses Pipeline on Overview, Components on Assets. Filter diagnostics with `/` and clear with `c`. |
| Help and exit | `?`, `q`, Ctrl+C | Open help, quit while browsing or exit from any mode. |

## Managed build

Install a stable .NET 10 SDK in the 10.0.1xx feature band as selected by
`global.json`. CMake locates the SDK host pack, downloads the SHA-256 pinned CUE4Parse source
and applies `libs/cue4parse-bridge/reader.patch` with Git. The patch exposes
original instance matrices, serialized index widths, cooked LOD availability
and caught inline material read errors. A per-container index preserves the
first package ID match and avoids linear scans on each package load.
The first restore may need network access. For offline use pass
`-DUNWEAVE_CUE4PARSE_URL=/absolute/path/to/archive.tar.gz` at configure time
with the same source archive. Build just the bridge after configuration with

```sh
cmake --build --preset clang-release --target cue4parse_bridge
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
process. Positional paths override the environment as a group. The test reads the environment and
skips snapshot checks when `UNWEAVE_CONTAINERS` is unset. Incomplete cook
configuration fails the checks. Use `ctest --preset clang-release -LE cook`
for the data-independent suite or `-L cook` for snapshot integration tests.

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

For conventional meshes, `Session::read_mesh` accepts an exact virtual
mesh export path. Pass a scene to `Session::read_meshes` for one result
per resolved mesh path. Check each expected result, its LOD issues and
the [placement records](../research/interop.md#static-mesh-placements).
The CLI and dashboard perform both steps when given a world.

With the environment above, compare a sublevel and its complete map.

```sh
build/clang-release/apps/extract/unweave-extract --map /Game/Maps/Ascent/Ascent_Art_A
build/clang-release/apps/extract/unweave-extract --map /Game/Maps/Ascent/Ascent
build/clang-release/apps/dashboard/unweave-dashboard
```

The application reports partial results for LODs with section records
but no render buffers. Ascent has 205 such LODs in this snapshot after
including template references. All affected meshes retain LOD0.
Use `application_run` and `ascent_meshes` in CTest for the shared pipeline,
cancellation, paint, instancing and geometry checks.

For the optional [full map cohort](../research/interop.md#full-map-cohort),
use the same environment after the Release build. This command runs two
passes in one session, prints per-world scene and mesh checks, allocations and timings to the terminal
and uses Linux `/proc/self/status` for RSS. It runs separately from CTest.
The 13.11 snapshot has six unresolved skeletal attachments, three empty convex elements and two render targets without ordinary mips per pass. The cohort also checks archive matches and decodes one top mip per material-linked texture format and class.

```sh
build/clang-release/tests/asset_cohort
```

For comparisons, `asset_cohort 8 4` uses eight native workers and four passes.
The default is one worker and two passes.

To reduce peak managed memory during long runs, try setting
`DOTNET_GCConserveMemory=5` for that command only. See the
[review measurements](../research/interop.md#follow-up-validation).
`Session::shader_catalog` returns a shared immutable catalog for the mount.
`Run::shaders` is empty when the request never reaches shader inventory.

For the optional detached decode comparison, run the following with the same inputs. It loads Ascent, selects eight 1024² DXT5 mip payloads in path order, closes the session and compares all decoded bytes using one and eight native callers. Timings include output allocation and thread startup. Map traversal and provider calls remain serialized.

```sh
build/clang-release/tests/texture_checks workers
```

The host currently loads its bridge from the configured build directory.
Keep that directory in place when running the executable. See the
[hosting and discovery results](../research/interop.md#linux-discovery-results).

### Inspect a texture

With the same environment variables as discovery, either executable accepts a full texture export path. Omit `--mip` for metadata only. An explicit zero-based serialized ordinal reads that payload and decodes slice zero.

```sh
atlas=/Game/Maps/Ascent/Ascent_Art_A_BuiltData.Ascent_Art_A_BuiltData:HQ_Lightmap0_14
build/clang-release/apps/extract/unweave-extract --texture "$atlas" --mip 0
build/clang-release/apps/dashboard/unweave-dashboard --texture "$atlas" --mip 10
```

The native `Session::read_texture` returns the original bytes for the selected mip. Call `decode(texture, slice)` separately for other cube faces. Pixel values retain the source transfer function. Unsupported formats can still be inspected through the raw API.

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
To load [local cook paths](#local-discovery) automatically, put the
`UNWEAVE_*` settings in the Git-ignored `.env.local` at the repository root.
Use one `NAME=/absolute/path` per line. The file is optional.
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

Generated pages and the search index live in `build/docs/`. Edit Markdown in `docs/`
and add new pages to the navigation in `zensical.toml`. Use relative links to
Markdown sources and fenced code blocks with language names. Use a
`mermaid` fence for diagrams. Search and Mermaid use Zensical's defaults.

[Zensical]: https://zensical.org/
