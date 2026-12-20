# Software architecture

Unweave will use C++23 libraries with synchronous calls and a small .NET 10 boundary for CUE4Parse. A caller can extract a scene, analyse a shader in isolation, resolve selected materials or export a whole map. The [roadmap](../development/roadmap.md) defines which capabilities arrive together and which decisions need review.

Unweave is designed to support Linux, Windows and macOS. During initial development, Linux is the sole build and validation platform. Dependency selection and implementation decisions must preserve future cross-platform compatibility, but additional platform builds, testing and CI infrastructure are deferred until explicitly required.

## Library boundaries

Arrows point to dependencies. Application code can call each native library directly. Only asset hosts the managed bridge.

```mermaid
flowchart LR
    P[package] --> M[material]
    P --> A[asset]
    M --> A
    M --> S[shader]
    S --> D[DXBC framing]
    A --> D
    A -. runtime .-> C[.NET bridge and CUE4Parse]
```

| Owner | Public capability and result | Boundary |
| --- | --- | --- |
| `libs/cue4parse-bridge` | Open a provider, mount inputs, use CUE4Parse's UE readers, return requested fields and bulk bytes in batches. | Keep managed objects, exceptions, mapping rules and provider lifetime here. No material policy or export logic. |
| `libs/asset` | Read a mounted cook by package, export, level or map. Return native scene and asset records, resource metadata and selected shader members. | Own game-specific interpretation of storage, geometry, texture data and cooked relationships. No GPU instruction analysis. |
| `libs/shader` | Accept bytes and stage/profile information when available. Return signatures, resource accesses, expression dependencies and gaps by output. | Works with standalone bytecode. No provider, game asset types, instance inheritance or renderer. |
| `libs/material` | Combine an asset selection with analysed programs. Return effective parameters, bound operations, remaining inputs and applicable variants per use. | Own the rules connecting UE metadata, code and placement. No file discovery or target-format choices. |
| `libs/package` | Consume native assets and, where available, resolved material results. Produce a usable export for the requested subset and a summary of losses. | Own target conventions and representation limits. No provider calls, shader selection or repeated resolution. |
| `apps/` | Parse inputs, select scope, call public operations, present results and choose process exit status. | Keep execution order here. Only the dashboard knows FTXUI. |

**Keep material separate.** Two instances can share every compiled Low pixel member yet bind different textures. A single placement can also select a component override and its own lighting data. The join needs both UE semantics and shader analysis. Putting it in asset would force extraction to know about computational tracing. Putting it in shader would break standalone analysis. See the [shared Low controls](../research/legacy-knowledge-recovery.md#defaults-expressions-and-referenced-objects).

The dependency on a library's result types need not load its runtime. Keep native records usable without a live provider, public headers free of managed and compiler types, and the hosting implementation private to asset. In particular, a shader-only build should configure without .NET, CUE4Parse, FTXUI or an export SDK. A library caller can package an already populated scene without running the application.

**Shared framing.** The LLVM-free `unweave_dxbc` target in `libs/shader` checks unaligned DXBC views, part coverage and DXIL program ranges. Asset owns UE wrapper tables and translates ranges to member-relative offsets. Shader owns program-local IDs and operations. Material owns the associations between them.

**Shader import.** [Standalone decoding](../development/setup.md#standalone-shader-decoding) reads ISG1 and OSG1 directly and preserves the PSV0 range. Each DXIL or optional STAT import uses a fresh LLVM context and verifier. A parser callback adjusts only the [known legacy layout](../research/dxil-tracing.md#import-contract) for import. The original layout remains on the program. LLVM-derived i8 strides, padding and implied alignments need independent proof before use for memory addressing. A metadata callback distinguishes typed resource placeholders during pointer upgrade. No compiler objects or input views survive the call. Container reflection stays separate from the executable so different containers can later share the same computation.

**Batch analysis.** The [shared runner](../development/setup.md#integrated-shader-analysis)
matches every archive map for a declaring SM6 material resource. It retains
the parent chain, ordered memberships, frozen root, mesh and pipeline slot
indices, archive and group identities and PSO stage references. Within a
map the frozen ordinal, shader frequency and output hash prefix must agree.
PSO links require the matching stage and full hash. The source tables
remain available even when a link fails validation. These are
candidate associations. Effective resource and draw selection belong to
material. The explicit member and full-cook scopes enter the same group
scheduler directly from the catalog.

One caller reads each selected archive group once. Native work detaches in
batches of up to 256 entries and 32 MiB of group payloads, with one larger
validated group allowed alone (64 MiB maximum). A group can span batches.
A oneTBB arena uses the requested participant budget including the caller.
A barrier separates import from per-entry checks. The caller merges results
in source order and publishes progress between batches. Cancellation keeps
finished batches and stops further provider requests.

The run interns the profile, DXIL version and exact executable bytes using
a hash and equality comparison. All entries request every output. One
representative byte copy and declarations per distinct program live until
the run ends. A separate bounded comparison table (96 MiB of bytes) can
reuse inspection of identical DXBC containers for repeated UE hashes.
The hash alone never establishes equality. Each entry checks the archive
frequency against the DXIL stage and keeps its own wrapper association.
Summary requests release graphs after collecting component and effect diagnostics.
Retained requests share immutable computations independently of reflection.
There is no cross-run cache.

A material consumer needs a retained run. Keep the declaring resource
and ordered slot together with the chosen entry when binding a program.
The program key alone cannot identify a uniform layout, texture, sampler
or placement. Use the resource's preshader programs and fields with the
wrapper's tables and the graph's byte or lane addresses. Match stages
through signature semantics and components, keeping any unresolved
alternatives. Runtime values and per-use substitutions belong in the
consumer. A value inside a [fixed recurrence](../research/dxil-tracing.md#ascent-loop-and-memory-review)
can change on each visit even though the node ID stays the same.

**Shader computations.** The entry function supplies SSA values, predecessor edges and stable instruction ordinals. Dominator, post-dominator and loop analyses are transient. The builder assigns an ID before following each demanded value and component, so it retains sharing and back edges without recursive expansion. A [program-local graph](../development/setup.md#querying-shader-computations) stores ordered operands, typed constants, guarded alternatives and indexed accesses. Sample occurrences remain distinct even with identical operands. Output values, write coverage and visibility have separate roots. Material can inspect a sample lane or replace a particular use in its own evaluation context while sharing the immutable program.

The retained [control flow](../development/setup.md#following-control-flow)
shares one body per loop. A consumer supplies its own visit state, actual
incoming edges and per-use bindings. Event order comes from the taken
blocks and instruction sites. Structural completeness, runtime inputs and
validity conditions are independent. A complete recurrence can still need
a bound check or fail to terminate on particular inputs.

A block names its innermost loop. Parent links and the original successor
edges identify reentry and exits. Output registers and mutable private
array elements use the same predecessor and simultaneous transition rules.
A dynamic private store is a single event with an address and payload.
Each lane retains its previous definition on a nonmatching update.
These rules apply to proven private storage. They supply no ordering
guarantee between GPU invocations.

[Geometry and compute effects](../development/setup.md#geometry-and-compute-effects)
use this same graph. Geometry snapshots register values just before each
emission. Compute preserves resource stores and indivisible atomic updates
as roots even when no returned value has users. Atomic old values, UAV reads
and shared loads can retain explicit visibility or ordering gaps. Shared
objects carry candidate writers and barriers once per object. Each consumer
supplies invocation state, active lanes and bindings. The library neither
expands a dispatch nor assumes disjoint resource views.

## Production data flow

The arrows show execution order. The application keeps earlier results available throughout the run. Material reads both assets and shader analyses. Package reads the original assets alongside resolved uses. Neither requires a copy passed through intervening libraries.

```mermaid
flowchart LR
    C[CLI] --> R[Shared run function]
    D[FTXUI dashboard] --> R
    R --> A[Extract] --> S[Analyse] --> M[Resolve] --> P[Package]
```

Only the source inputs and requested final products require files. Both front ends pass scope, stopping point, work budget and optional progress reporting to the same application function. At each milestone the function calls only the available libraries. Stopping returns the requested result and summary to the caller without writing a checkpoint. A later run can start cold. A full run follows this order.

1. **Select and read.** Open the source once. Index mounted containers, resolve the requested world or objects and follow their dependencies across package boundaries. Preserve the authored mesh, component overrides, instance indices, LODs, sections and build-data references independently. Keep UE units and basis explicit. Decode stored attributes once. Compose placement transforms without baking them into shared mesh buffers.
2. **Identify shader inputs.** Asset owns the package store, archive and group layout, decompression, frozen map rows, shader-map order, pipeline-cache records and UE wrapper around D3D code. Preserve parent links, static flags and the object declaring each resource. Leave inheritance, preshader evaluation and draw selection to material. Preserve original member identity and expose the inner byte range. Material can narrow relevant candidates from metadata before expensive analysis. In a run ending at shader, analyse the explicitly selected members without requiring material. Both paths use the same asset lookup and shader functions.
3. **Analyse unique programs.** Shader owns the DXBC container from its magic onward, DXIL decoding, signatures, instruction semantics and backward slices. Keep sample occurrences and coordinates, sampler handles, register class/space/range, buffer byte reads, predicates and discard effects. Leave unresolved inputs symbolic. Return structured results in memory. A human-readable listing is an optional diagnostic.
4. **Resolve each use.** Material chooses the effective instance, follows complete parameter identities through the chain and layer remaps, and identifies the static resource owner and quality. It evaluates CPU preshaders, joins buffer reads and wrapper tokens to uniform expressions, and supplies texture, vertex and placement inputs. Apply established pass and vertex-factory rules. Retain alternatives when missing state would change the result. Separate base colour, lighting terms and final shaded outputs to avoid lighting a result twice.
5. **Export the requested subset.** Package converts coordinates, units, winding, tangent convention, colour and channel layouts exactly once for the target. Reuse mesh data where possible, preserving distinct material/paint variants. Report unsupported operations and lossy substitutions with their affected uses. Write final output only after validating references. An interrupted export must not replace a previously good product with an incomplete one.

For a full map, index lightweight metadata first. Process independent selections in bounded batches in the same order when a complete set of decoded images or program graphs would be too large. Retain shared objects across batches where useful. A bounded batch can finish before the next starts. No queues of concurrently executing stages are required. Expose an asset operation to read a selected bulk payload so the caller can defer unused mips or groups. The application arranges any such reads while the session is open. Downstream libraries do not secretly remount or fetch assets.

### Public calls and lifetimes

- Make each operation usable directly from C++, with typed inputs, explicit scope/options and an owned result. Accept read-only views of large inputs for the duration of a call. A caller should be able to ask for a mesh or a shader without constructing a map-wide job.
- Keep the standalone CLIs thin. The extract and pack commands call the dashboard’s shared run function with different endpoints. The standalone shader CLI links only the shader library and can accept a bytecode file supplied by the user. Integrated calls pass that same function a view into an extracted member. Neither application needs to invoke the other.
- The application owns the extraction session, results and run settings. The session releases provider resources through RAII. Fully materialized native records survive session close. Requests for unread data require an open session. Keep that distinction visible in the API.
- Own large buffers once in the producing result. Prefer moves, stable indices and `std::span<const T>` over per-element objects. A view cannot outlive its backing storage. Long-lived associations use typed indices scoped to the owning result or stable source identities. Never retain a pointer into a growing vector. If a downstream result needs the source to interpret its IDs, require the corresponding owner as an explicit input.
- Distinguish cook and physical container, package and exact export, mesh and placed section, shader-map ordinal and compiled program. Share analysis by identical code bytes and relevant analysis options. Preserve wrapper bindings per member even if inner bytecode matches. Share resolved values only when all relevant overrides and inputs agree.
- Keep compressed source data when useful. Decode a texture at the required mip and precision, retaining alpha, colour space and sampler interpretation separately. Avoid expanding every atlas to float RGBA or retaining a full disassembly for every shader. Discard decompression scratch, unused compiler objects and completed output buffers promptly.

For example, the [Ascent instanced wall](../research/legacy-knowledge-recovery.md#instanced-mesh-shader-pairing-example) has five instances of one mesh. Asset preserves the Concrete slot and the StoneBrickWall override. Shader analyses the distinct candidate programs once. Material binds the override and checks the applicable vertex inputs per placement. Package can share position data while retaining distinct placement transforms. An ambiguous native draw does not prevent exporting the geometry.

## Managed boundary

Use [framework-dependent .NET hosting](../research/interop.md) as the first implementation. Initialize the runtime once per process. Keep one opaque managed session per open cook and close it after outstanding calls finish. A missing runtime, mapping file or compression library should produce a specific error when opening the source.

Use a narrow C-compatible calling convention with fixed-width scalars, length-delimited UTF-8, explicit byte counts and simple contiguous records. Group work by logical object or batch. Pass caller-owned native destination spans for large payloads where sizes are known. For variable data, agree on required capacity before filling, retaining the already decoded result until the transfer finishes. A size query must not trigger a second parse. Copy once when a managed buffer cannot safely be shared. No managed pointer, pinned reference or allocator responsibility escapes the call. Validate sizes, alignments and record compatibility on both sides.

Follow the [extraction inventory](../research/interop.md#extraction-requirements-for-milestone-1). Start with stock core and selected raw properties. Conversion is unnecessary for this boundary. A C# field projection is appropriate when CUE4Parse already decoded the object. Put custom cook-specific decoding in native asset when the upstream reader exposes only raw data. Each field has one authoritative decoder. The [reader concurrency investigation](../research/interop.md#concurrent-reader-access) explains the initial access limit.

## Execution and performance

Target the Ryzen 7 5800X3D (8 cores, 16 hardware threads), 64 GB RAM and Linux first. Keep execution CPU-based. The RTX 2070 Super is available for later viewing or a demonstrated compute need. No graphics device is required to inspect cooked data or analyse DXIL.

Use one configurable CPU work budget per run. Start with **eight participating threads including the calling worker** for CPU-heavy native loops. Always support one. Extraction alone defaults to one because native validation accounts for little of the measured time. With multiple workers, validation of detached meshes can overlap the last provider read in each batch of up to 32. All validation finishes in place before reporting progress. No additional mesh buffers are queued. The terminal redraw thread and runtime housekeeping are outside this work budget. Keep one high-level component active at a time. Give the active component the budget and avoid nested pools. Keep mounting, key changes and disposal exclusive.

During extraction serialize only calls into the shared provider, including lazy object traversal. With a budget of B > 1, one caller can read the next batch while up to B − 1 participants process previously detached native buffers. Bound outstanding bytes and release provider access before native processing. All B participants can work on purely native batches. With one participant alternate reads and processing synchronously. Count the provider caller in the budget. Limit internal codec and managed parallelism where supported and measure its impact separately. The budget cannot enforce a process-wide thread limit on .NET.

| Work | Independent unit | Shared constraint |
| --- | --- | --- |
| Extraction | Detached mesh LOD, image mip, independent compressed group where the codec permits | Single owner of mutable provider state. Bound by bytes in flight as well as item count. |
| Analysis | Unique compiled program | Use independent compiler contexts unless sharing is documented safe. Release temporary listings after building the analysis. |
| Material | Independent owner or instance after indexing parent relationships | Read immutable source data. Detect cycles. Reuse invariant work and separate placement-specific inputs. |
| Packaging | Independent texture encoding or mesh conversion | Assign deterministic output indices first, then serialize the final container in stable order. |

Use [oneTBB](https://github.com/uxlfoundation/oneTBB) when the first meaningful parallel loops exist. A bounded task arena and ordinary parallel loops fit uneven work sizes without a custom scheduler. Keep task types out of public headers. Accumulate results locally, merge by source order and avoid a lock per vertex or instruction. Respect downstream codec threading. More workers cannot solve a serialized reader or a memory-bandwidth limit.

Measure a focused object, one representative sublevel and a full map in Release. Compare one versus eight workers and try sixteen only where useful. Record elapsed time, processed units and approximate peak memory for the same inputs. Separate cold mounting from repeated reads. Investigate the largest cost first, including boundary calls, repeated group decompression and duplicate image decoding. Per-run reuse is sufficient initially. Add persistent caching only for a measured repeat cost, with inputs, version and options determining validity. A cold run must remain correct.

## Terminal dashboard and diagnostics

The [dashboard](../development/setup.md#dashboard) lives in `apps/dashboard`. The executable and its tests link the same application target, `unweave_dashboard`. Only the dashboard uses [FTXUI](https://github.com/ArthurSonzogni/FTXUI). The extraction CLI and production libraries remain independent.

Application headers live under `include/dashboard/` and implementations under `src/`. The main thread owns the terminal and polls a small snapshot every 100 ms during a run. Only tests use the fixtures in `tests/fixtures/dashboard/sample.cpp`.

Dashboard stages default to `Result::unavailable`. Set a stage’s result in `src/live.cpp` when it has a live producer. Its status controls access to timings, diagnostics and drill-downs. Counts belong to the stage, so a measured zero stays visible and missing results display as N/A.

| Responsibility | Where to change it |
| --- | --- |
| Presentation data | `data.hpp` describes the report, stage timings, counts and diagnostics. `explorer.hpp` holds issue records and filter rules. Both are independent of FTXUI. |
| Selection and filtering | `State` owns the report, explorer, active page, focus and edits. The explorer sorts and filters indices. Issues and diagnostics use the same `Cursor` to keep selection visible while scrolling or resizing. |
| Composition | `layout.hpp` calculates dimensions. `src/view.cpp` composes the frame, sidebar, content, footer and modal. Functions in `src/panels/` read a const view of state and build FTXUI elements for the visible rows. |
| Shared visuals | `src/widgets/theme.hpp` defines semantic colours. The other widget headers provide panel borders, labels, markers, metrics, status formatting, sortable headings and charts. Chart implementations live in `src/widgets/`. |
| Interaction | `src/input/` handles navigation, keyboard shortcuts, mouse events and editing. Each render rebuilds `Targets`. FTXUI fills the boxes with final screen coordinates during layout. Clickable shortcuts route through the keyboard handler. |

To add a read-only panel, compose existing widgets into rows, pass them to `style::panel` and place the result in the relevant page. For a focusable panel, use `View::panel` with a `Pane` identifier so focus styling and mouse geometry stay together. Include a new focus destination in the navigation order and handle its selection and activation in `src/input/`. Use `Targets::link` for actions that already have keyboard shortcuts. Keep one-off formatting local to the panel. Extract a widget when multiple panels need the same presentation or behaviour.

One dashboard worker calls the synchronous `unweave::run` in `apps/run`. The CLI and dashboard use the same request resolver. Automatic runs a map through analysis when available and extraction otherwise. Explicit endpoints must be available. A shader member or SM6 audit needs no map. Texture inspection ends at extraction. Discovery opens Run setup in the dashboard and prints the inventory in the CLI. Only an explicit selection starts a bulk run. Material resolution and packaging remain unavailable.

A request normally opens a fresh session. An all-maps request discovers primary worlds once and visits them on that mount. A caller can also supply an open session. Only the session's clean catalog is shared between maps. The runner calls the per-map callback synchronously while the assets and any retained graphs are alive, then keeps progress and errors for the batch summary. The dashboard builds compact report and explorer pages before releasing each map. CSV export follows filtered indices in display order.

Each component returns its own useful counts and item diagnostics. An optional lightweight callback publishes batched progress using the same counters. Workers reduce local counts before publishing. The application stores a small snapshot, refreshes the display a few times a second and posts a final update on stage completion. No core code renders text, waits for a UI or reads a report. Closing the dashboard requests cooperative cancellation at safe batch boundaries, joins the worker and then releases the session.

| Stage | Primary display | Useful breakdown |
| --- | --- | --- |
| Asset | Requested and read packages/exports, placed sections | Mesh LODs, instances, images/mips, missing references, linked build records, shader groups and members |
| Shader | Unique programs analysed out of selected programs | Stage/profile, traced components, discard predicates, stream and resource effects, gaps affecting a requested root |
| Material | Resolved, partial and unresolved material uses | Effective texture bindings, CPU reads supplied, ambiguous variants, affected placements or triangles |
| Package | Written objects and images out of those selected | Reused meshes, approximated materials, omissions and write failures |

Show **unavailable** for functionality that has no implementation, **skipped** for an unrequested stage and **blocked** when a prerequisite failed. For an implemented operation report complete, partial, unresolved and failed items separately. Count each requested item once per operation. A missing reference can leave a usable partial scene. An unsupported shader instruction can leave one output unresolved. A corrupt record is a failure. Mark cancellation explicitly and keep unprocessed work out of failure counts.

Display the unit and denominator beside each ratio. While discovering work show counts without a fictitious percentage. When a population is known, report complete items over eligible requested items, with partials separate. Show unavailable capabilities alongside that ratio. Never equate candidate count with resolved material uses. For example, two placements each with three candidates are two uses and up to six links, possibly only one unique program.

Use `std::chrono::steady_clock` for total elapsed and per-stage wall time. Sum intervals per stage across batches. Show major subdivisions such as mounting, image decoding or DXIL decoding when helpful. Parallel worker durations overlap and must not be added to the wall clock. Include a few representative causes grouped by operation and reason, with source object, shader or offset where available.

### Failure handling and engineering evidence

Use a typed failure result such as C++23 `std::expected` when a call cannot deliver a usable result. Otherwise return the usable result with its item outcomes. Reserve exceptions for exceptional failures and translate them at ABI and application boundaries. A missing required cook input stops extraction. A missing optional atlas affects its placements. Record the failing operation, identity, concise reason and relevant expected/actual values. Exclude keys and secrets. The CLI must distinguish failure to fulfil the request from a completed run with limitations.

Use established UE behaviour when the data conforms. Source inspection, cooked layouts and reverse-engineered computations can each justify implementation. State consequential assumptions such as requested quality. Identify heuristic substitutions such as an approximate export material where users encounter them. Leave genuinely missing inputs symbolic or unresolved. For example, use the [Rainpipe single-sample operation](../research/legacy-knowledge-recovery.md#worked-forward-calculation-foxtrot-rainpipe) where the bytecode contradicts the generic two-sample HQ equation. Revisit the specific conflict. No per-result evidence ledger or game-side confirmation gate is proposed.

## Repository and dependencies

Follow the existing `libs/` and `apps/` layout. Give each native library a CMake target, public headers under its own `include/` and private implementation under `src/` as code arrives. Keep the run function in application code shared by the relevant targets. Use `tests/unit`, `tests/integration` and `tests/regression` through CTest. Keep large local inputs outside Git. Python remains uv-managed tooling. Neither `research/` nor diagnostic outputs participate in production builds or runtime.

| When | Recommendation | Constraint |
| --- | --- | --- |
| Extraction | .NET 10 hosting, CUE4Parse core with locked NuGet dependencies, compatible local mappings and compression support | Keep Conversion optional. Select an in-process BC decoder such as [bcdec](https://github.com/iOrange/bcdec) only for formats that need it. |
| First dashboard and parallel loops | FTXUI for the executable, oneTBB for native parallel work | Link privately where used. Preserve headless and single-worker operation. |
| Analysis | Private LLVM 23 BitcodeReader and signature reader with [pinned Microsoft DXC constants](../research/dxil-tracing.md#what-needs-a-dxil-decoder) | Keep LLVM and DXC types private. The extraction-only build shares just the container reader. |
| Packaging | Evaluate [fastgltf](https://github.com/spnda/fastgltf) for glTF 2.0/GLB writing and an image encoder appropriate to the chosen texture format | Check writer support, memory use, target readers and licensing before adopting. Use the [Khronos validator](https://github.com/KhronosGroup/glTF-Validator) as an independent development check. |

Pin selected dependency versions when introduced. Avoid unconditional downloads or repository-wide links for optional targets. Keep the existing CMake/Ninja presets and SDK policy. No new application dependency is needed for this plan.
