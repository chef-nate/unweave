# C++ and C# interoperability

The asset library hosts framework-dependent .NET 10 in process. See
[local discovery](../development/setup.md#local-discovery) for inputs and commands.

1. `libs/asset/src/host.cpp` uses nethost to locate hostfxr and resolves the
   Cdecl bridge entry points once per process using the bridge runtime
   configuration and `load_assembly_and_get_function_pointer`.
2. `Session::open` passes UTF-8 path views to `libs/cue4parse-bridge/Bridge.cs`.
   A managed handle owns the provider until the native session closes.
   Open, discovery, reads and close are serialized. Errors carry a stage
   and a message. Codec instances persist across sessions.
3. `Session::discover` receives synchronous batches of UTF-8 paths and
   16-byte rows. A container row starts a group that can span batches.
   The callback copies each package path and optional IoStore ID into
   native storage, retaining game map paths separately. No managed pointer
   survives the callback. Sorting and map deduplication run outside the lock.
   The CLI prints the same inventory, counts and durations available to a UI.

[Microsoft's native hosting guide](https://learn.microsoft.com/en-us/dotnet/core/tutorials/netcore-hosting)
describes the SDK headers and runtime initialization. This path requires a
compatible installed runtime. The Arch SDK here includes the hosting headers
and libraries. The Linux test exercises this path even without a cook.

## Linux discovery results

Compared commit `888a08d` with the reviewed implementation on the same
project-local 13.11.00.6022148 cook. Each measurement used one warm-up and
five fresh Clang Release processes on a Ryzen 7 5800X3D with .NET 10.0.16,
native Oodle and zlib-ng. The OS file cache was warm. Medians are independent.
The total sums stage durations per invocation before taking the median and
excludes printing and shutdown. RSS is the Linux process high-water mark
from `wait4`, including the runtime, provider and native inventory.

| Operation | Before | After |
| --- | ---: | ---: |
| Locate runtime and resolve bridge | 36 ms | 37 ms |
| Validate inputs, initialize codecs, mappings and provider, register containers | 174 ms | 181 ms |
| Submit key, mount and finish provider setup | 634 ms | 377 ms |
| Enumerate, transfer, sort and discover maps | 197 ms | 114 ms |
| Total through discovery | 1,044 ms | 711 ms |
| Peak RSS | 488 MiB | 429 MiB |

The provider read global data separately and mounted 14 PAK and 14 IoStore
indices. All 293,241 UE package entries were in IoStore. Of 925 unique
`.umap` paths under `ShooterGame/Content/Maps/`, 43 were under Ascent.
This includes sublevels and menu maps. No world was loaded to infer active levels.
The integration test compares every package path and ID by origin after
closing and reopening in one process and checks the BasaltB package identity.

The before and after inventories had identical SHA-256 digests over the
ordered container names, package paths, ID presence and values, counts and
map listings. Payloads were outside the comparison.

### Targeted reads on 13.11.00.6022148

`Session::read` uses the mounted provider directly. Physical filenames use
the file index. A leading slash selects a virtual package and triggers
`LoadVirtualPaths` once per session. Package reads return physical origin,
ID where available, package name and table counts without selecting a default
export. The optional suffix names the export and its complete outer chain.
Matching is case-insensitive and preserves the cooked spelling in the result.

The pinned [IoPackage reader](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/IoPackage.cs#L514-L649)
returns the first leaf match from `GetExportIndex`. Instead, `Read.cs` checks
the [relative outer path](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/AbstractUePackage.cs#L190-L211)
of matching leaves and rejects ambiguity. It forces the selected lazy export
with serialization failures enabled so a thrown reader error cannot become
a successful partial read. This setting is process-wide. The typed
`Parent`, `PersistentLevel` or `StaticMesh` index resolves through its original
owner and realm. The callback copies one summary and optional target identity
into C++. A caller can read that path separately. No package cache or managed
object survives in the native result.

| Linux integration case before discovery | Observed result (zero-based export indices) |
| --- | --- |
| BasaltB in chunk 1, ID `3CB6FDEF58052509` | `MaterialInstanceConstant` 0 with 9 properties. Parent resolved to `BaseEnv_Blend_MAT_V4` in chunk 0. Reading that path returned `Material` 0 with 16 properties. |
| Ascent root map | 258 exports and 111 imports. World 257 points to `Ascent:PersistentLevel`, Level 128. |
| Ascent_Art_A scaffold | `PersistentLevel.AScaffold_3_ConcreteWallB_5.InstancedStaticMesh` selected component 201 and resolved its StaticMesh to `AScaffold_3_ConcreteWallB` export 2. |

One instrumented Release run took 30 ms for the first physical Ascent package,
422 ms for the first virtual BasaltB read including alias setup and JIT,
2.7 ms for a repeat, and 102 ms for the scaffold component. Three separate
discovery-only runs took 103–106 ms for discovery with at most 426 MiB peak
process RSS. Both opens in the cook test read objects before discovery.

Selection scans the requested package's export table once and constructs
outer paths only for matching names. Payload reads and imported package
tables can dominate. [IoPackage.ImportedPackages](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/IoPackage.cs#L312-L329)
can load all direct imports on first use. For scene traversal, keep a level
package live during its batch and walk its existing indices. Repeating
`read` per component would reload that package and rescan its exports.

### Repeated package loads

`CookProvider.LoadPackage(GameFile)` reuses packages still alive in the same
session, keyed by mounted file object identity. Both direct requests and
IoStore imports reach this override under serialized provider access.
The dictionary retains one weak handle per touched file until close. It
does not root package graphs, cache failures to open or require eviction
ordering. Native results remain independent of collection.

Temporary counters on the original two-pass geometry cohort measured
245,675 package constructions for 24,553 distinct mounted files. Weak
reuse reduced constructions to 181,317. Geometry took 8.41 and 7.41 s
versus the original 10.01 and 9.44 s, with identical result counts.
Reader-thread mesh allocations fell from 15.2 to about 10.5 GiB per pass.
Peak RSS was 1,705 MiB. Collection timing varies, including between
baseline runs. These figures precede template reference recovery.

### Ascent scene traversal

`Session::read_scene` accepts a virtual world export. The default returns
its persistent level and outgoing stream records. `Scope::referenced` visits
each stream depth first. The active ancestor list guards cycles. Separate
branches can place the same world independently. A failed root returns an
error. Check each level's `issues` for partial results, including unreadable
actors, components and streams or unresolved attachments.

C++ controls scope and retains the graph. Each serialized `ReadLevel` call
loads one world package, follows its persistent level, reads the actor slots
and scans export metadata for actor components. Follow intermediate outers
to the owning actor as in UE 5.3.2 `Engine/Private/Components/ActorComponent.cpp:322`.
A direct-outer check lost the Range dummy's nested FogOfWarDebugComponent.
Also follow `ULevel.ModelComponents`. These have an empty `actor_export`.
The old actor-only walk missed 33 level-owned model components across
Bonsai, Jam, Rook and Engine Entry. `Level::coverage` counts slot exclusions
and non-component subobjects separately from `issues`.
Ownership and attachment are separate. Actor root and component parent
indices are zero-based within that occurrence. The bridge uses the original
indices internally and returns batches of up to 256 records with a shared
UTF-8 buffer. Managed package references stay local to the call.

`Level.cs` searches templates independently for each relative transform
channel and falls back to zero translation/rotation and unit scale. The
stream placement applies to unattached actor roots and level models.
Use independent position, rotation and scale operations as in
`Engine/Private/LevelUtils.cpp:486–535`. Attached components
compose with the parent's cached world transform through any static mesh
socket, then replace absolute channels. See UE 5.3.2
`Engine/Private/LevelUtils.cpp::ApplyLevelTransform`,
`Components/SceneComponent.cpp::CalcNewComponentToWorld_GeneralCase` and
[CUE4Parse FTransform multiplication](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Objects/Core/Math/FTransform.cs#L345-L381).
The returned transform uses reader float precision in UE centimetres.

On 13.11.00.6022148 the root had 43 outgoing streams. Following them yielded
44 occurrences including the shared AuxiliaryZones world outside the Ascent
directory. The Linux test found 7,099 actors, 9,621 components, 1,481
attachments and no reported issues. The retained scaffold origin matched
(6400, −7800, 475) cm within 0.01 cm. The gameplay attacker decal's local
−5 Y becomes +375 Z through its scaled, rotated parent before root placement.
No named socket or absolute channel was observed in this sample. Runtime
spawns, script modifications and visibility decisions are outside this graph.

Three Release runs took 2.04–2.14 s (median 2.07 s, peak RSS 546 MiB)
for the entire scene test including opening,
persistent and referenced reads, closing and native checks. Work per
occurrence scales with the export table, actor slots, component metadata,
template depth and payloads loaded through imports. The native graph
retains each occurrence. Within a traversal, identical placements of the
same issue-free leaf reuse a detached copy. Other occurrences repeat
traversal, with weak package reuse while the managed reader is still live.

**Actor root cost.** Deserializing two Triad training actors just to read
`RootComponent` expanded 100,698,627 and 297,712,339 byte exports containing
AI distance tables. Their level calls allocated about 1.42 and 4.10 GB
respectively. The pinned [UScriptArray reader](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Objects/UScriptArray.cs)
materializes each element. The bridge now recognizes a single directly
owned, unattached `DefaultSceneRoot` with its generated template and Simple
Construction Script creation method. Otherwise it reads the actor's root
property. See `Engine/Private/SimpleConstructionScript.cpp:650` and
`SCS_Node.cpp:156`. This is a cook-specific inference. All 1,714 observed
DefaultSceneRoot occurrences matched the actor root set in the original
walk. Both training actors had serialized root export 6. Their packages
still need decompression. Triad traversal fell from 9.7–11.1 s to 0.39 s,
with end-of-map RSS falling from about 4,200 MiB to 1,046 MiB.

### Static mesh placements

`Level::meshes` links to the component by level-local index. Keep the
component transform for a single mesh. ISM and HISM entries retain the
original array order, including entries omitted by render ordering.
`instances[i]` is source index i. Use its optional world matrix directly.
The pinned patch exposes the original Transform field directly because
TransformData decomposes the matrix. Multiply
row-vector local by component world once, retaining nonuniform scale
and shear. The reader supplies float precision.
An omitted instance array can inherit from a template. A present empty
array stays empty. The source path, custom float stream, stride and
reorder tables refer to the same owner.

Resolve StaticMesh and OverrideMaterials independently along the component
template chain. A present null mesh or empty override list terminates that
lookup. `mesh_source` and `overrides_source` distinguish absent tags, local
tags (empty string) and inherited tags (template path). Signed link indices
belong to that source package. Ascent's attacker spawn dome inherits
Sphere_NormalFlip and one override from StaticMeshComponent_30. Its
CompassPOI_Base sphere explicitly clears both properties. The targeted
read and static socket lookup use the same mesh lookup.

Optional visibility, hidden-in-game, main pass and instance cull settings
reflect serialized component or template tags. They cannot establish final
runtime visibility or whether a blocking volume should be drawn. Keep the
HISM built count and cluster tree with the original sorted and reorder
arrays. Node instance ranges refer to render ordering. Cluster bounds and
optional scale ranges stay in source space. No AdditionalRandomSeeds tag
appeared on the inspected instance data owners.

A zero package index denotes a null link. A nonzero index with no target
indicates failed resolution. Keep slot order including null overrides.
Component LOD build IDs, BGRA override colours and painted vertices are
separate from shared geometry. Check both level and mesh component issues.
Spline deformation is unavailable. Counts describe serialized placements,
independent of visibility. The full Ascent selection yielded 9,983 placements
including 6,136 source instances, with 82 unassigned components.

### Conventional mesh geometry

`Session::read_mesh` loads one exact export. `Session::read_meshes` uses
the resolved scene paths in first-use order and checks container and export
index on load. A fresh call reads each resource once, including any failures.
The path-keyed native result survives session close. For each LOD the bridge
reserves native arrays once and fills them while the CUE4Parse object is
live. Calls into the provider stay serialized. Cancellation is checked per
mesh and progress is published every 32 resources and at completion.

Keep LOD and section order. `MeshLOD::available()` checks for the conventional
streams. Inspect `issues` for invalid ranges or unsupported data. An unavailable
LOD can still carry sections and screen size. The main index buffer addresses
the original vertices. Reversed, depth, reversed depth, wireframe and adjacency
buffers are separate. The [reader patch](#source-index-width) preserves the
serialized width independently for each buffer that supplies the flag.
Unavailable buffers have no inferred width.

Each material slot retains optional UV channel metadata including both
flags and all four local densities. These values describe streaming density,
independent of the number of UV sets on an LOD. The mesh also keeps the
BodySetup package index and resolved identity for later collision work.
A repeated mesh path with contradictory container or export identities
now yields one explicit failure in the path-keyed result.

Positions are local centimetres. UVs are vertex-major floats with the channel
count and source precision recorded. For this cook the bridge reverses the
reader's unsigned bias on packed tangent X and normal Z. `PackedBasis::unpack`
uses signed lanes divided by 127 and computes Y as cross(Z, X) times Z.w.
See UE 5.3.2 `RenderCore/Public/PackedNormal.h::GetVectorRegister` and
`LocalVertexFactory.ush`. Stock high-precision tangents would already have
been reduced to eight bits and trigger an issue. No such LOD was observed.
`StaticMesh::material_for` follows the section slot and preserves an unresolved
non-null override. `MeshLOD::accepts_paint` checks all section maxima as in
`StaticMeshRender.cpp:2257–2272`. Empty source colours remain empty.

On Ascent the scaffold wall had 12 vertices, 18 indices, two UV sets and
one section. Its five placements share the Concrete mesh slot and use
StoneBrickWall_B_M0_MI. The first source translation (432.64, −712.536, 0)
became (6832.64, −8512.536, 475) cm. The roof check counted 248 unique
BGRA combinations and 242 alpha values. The foundation's 958 paint entries
differed from the 958 mesh colours.

HURM_Helix_ART_Background contained the populated custom stream on
Boat_0_LongThaiA2.InstancedStaticMesh. The 13 source entries each had
three floats. The first float was 0.630757 and the last 0.337164.
`MeshComponent::custom_values(i)` returns a view only when the source
index and total length agree with the stored stride.

### Integrated extraction checks

#### Milestone 1 review

Starting point `7e93a37`. Linux, Clang Release, same local 13.11 cook.
The scope is conventional geometry, material inputs and selected shader
and image payloads. The following checks distinguish observed results from
remaining gaps.

| Area | Evidence and limits |
| --- | --- |
| Mount and identity | Missing inputs, invalid mappings, reopen and file descriptor checks, exact subobjects and cross-container parent in `valorant_13_11`. The v25 pipeline header supplies game build 6022148. Discovery alone cannot certify the release or mappings. |
| Scene and geometry | Stream occurrences, absolute channels, template sources, ISM order, custom data, paint, collision and registry joins. The scaffold, Ascent tree UV2 and Canyon wall UV3 are controls. [Stored index width](#source-index-width) is taken from the stream even for small indices. |
| Lighting and images | Distinct HQ, AO, shadow and per-instance data. Metadata is separate from selected ordinary mip bytes. The cohort samples each linked format/class combination. Virtual tile assembly and runtime surfaces remain outside the ordinary decoder. |
| Material inputs | `Material::properties` retains serialized root fields and nested `BasePropertyOverrides` including override bits. BasaltB has a stored cutoff without an override tag. UE 5.3 `MaterialInstance.cpp` tests the bit before applying the value. Preserve absence. Uniforms include layout name and flags, collection IDs, VT stacks and preshader name offsets. Typed cached defaults, layer and blend links, remaps and caught inline shader-map errors are retained separately from direct overrides. |
| Shader data | The session shares one successful immutable catalog across map runs. Cancelled or partial catalogs are never cached. Group reads compare the requested 12 bytes and resolved range against the TOC, preferring the archive owner. The pinned reader can accept a hash match. An altered index is rejected before a valid compressed read. StoneBrickWall tests check frozen ordinals, two wrappers and damaged ranges. Archive matches count slots, without claiming every member was decoded. |
| Application | Shared run function, headless Ascent and interactive dashboard, cancellation, restart and partial diagnostics. Both clients accept the same native worker budget. Provider calls remain serial. |

#### Performance review

The original shader phase rebuilt 28 archives, 43,612 maps and 352,758
outputs per selection. Reusing the catalog reduced summed shader time from
4.87 to 0.34 s over both passes and wall time from 66.17 to 61.25 s.
The session retains the native catalog until close, and outstanding results
share its lifetime. The application still builds the two platform hash sets
per selection.

A temporary managed probe compared identical two-pass reads with catalog
reuse, before and after reusing the material projection stream. Reader-thread
allocations from projection fell from 9.57 to 3.36 GB, process managed
allocations from 78.55 to 72.32 GB, Gen 2 collections from 148 to 121 and
GC pause time from 4.43 to 4.34 s. Wall time was 63.38 and 60.06 s.
The largest stream capacity was 569,628 bytes in both runs. The stream is
reset before each export. Native results own their contents. No package
graph is retained by the stream.

Peak RSS varied from 1,791 to 2,420 MiB in those instrumented runs.
Allocation savings do not imply lower peak RSS. A separate run with
`DOTNET_GCConserveMemory=5` took 61.38 s and peaked at 1,331 MiB.
On the final clean build the same setting took 62.21 s and peaked at
1,350 MiB, with the same reported data as the default run.
This is an optional process setting. The library leaves runtime GC policy
to the host. No forced collections or persistent cache were added.

A cold Ascent `perf` sample at the starting commit attributed 37% of
user cycles to JIT-generated code, 28% to CoreCLR, 15% to the JIT compiler,
5% to Oodle and 1.7% to the native executable. At 1,392 samples this is
a coarse breakdown. The managed reader remains the principal throughput
constraint. A native pool for the small validation loops has limited scope
to improve wall time. The [reader concurrency risks](#concurrent-reader-access)
still apply.

#### Final validation

The clean Release build returned the same 250 cohort output rows as the
starting run after removing timings, allocations and RSS and excluding the
new totals lines. The comparison covers reported data. Individual checks sample payloads. Each pass covered 927 worlds, 197,937 placements, 23,885 mesh
reads, 17,261 materials, 23,551 texture records and 46,744 matched slots
with zero failed reads. The 1,029 unavailable LODs, six skeletal attachments,
three empty hulls and two render targets per pass were unchanged.

| Seconds across both passes | Starting commit | Reviewed build |
| --- | ---: | ---: |
| Levels | 23.95 | 24.14 |
| Meshes | 17.03 | 16.69 |
| Materials | 15.54 | 14.03 |
| Texture metadata | 2.26 | 2.17 |
| Shader inventory and matches | 4.87 | 0.34 |
| Wall time including startup and checks | 66.17 | 59.55 |

Host, initialization, mount, discovery and first virtual package took 34,
166, 332, 97 and 297 ms. The process used 62.39 s user and 3.34 s system
CPU (110%). Peak RSS rose from 1,878 MiB on the local starting run to
2,430 MiB at Bonsai on pass two, 80 MiB above the earlier published peak.
RSS after releasing each pass was 1,353 and 1,399 MiB. Peak memory remains
sensitive to managed collection timing. Two passes cannot establish a bound.

Cold Ascent Art A took 1.78 s wall at 549 MiB. The selected HQ lightmap
took 1.04 s at 408 MiB including 16 ms to decode. The detached 32 MiB
comparison matched every byte in 52–56 ms with one worker and 11–12 ms
with eight. For three cold full Ascent runs, headless wall time ranged
from 4.18 to 4.53 s. The dashboard reached its final status in 3.82 to
4.51 s in a 180 × 50 pseudo-terminal. Median CPU including startup and
exit was 5.48 s headless and 5.84 s interactive, including the result
browser and redraws. The timing spread exceeds the difference in median
wall time. Both showed 9,983 placements and 1,848 matched slots. A separate
interactive run cancelled a repeat and completed the next request.

All four Linux presets passed 11 tests with real inputs. Address and
undefined behaviour checks ran with leak detection disabled. The native
unit and regression tests also passed LeakSanitizer. A separate unsuppressed
`asset_inputs` run reported 58,546 bytes in 83 allocations at exit with
CoreCLR, globalization and ICU allocating frames. The follow-up reproduced
the same total. A diagnostic run excluding only those source paths reported
no residual leaks (37,350, 1,536 and 19,660 bytes excluded respectively).
The repository carries no suppressions. Hosted leak freedom remains unverified.

#### Follow-up validation

The patched reader retains the original instance matrix, the index width
and the reason a conventional LOD is unavailable. All 1,029 unavailable
LODs per pass were explicitly cooked out. Each pass also checked 61,661
cached parameter defaults, 222 populated layer stacks and 263 nonempty
parent remaps among 15,245 serialized remap arrays.

In Release, dispatching one task per mesh took 68.27 s for two passes
with eight workers. Validating detached meshes in batches of up to 32
took 58.13 s with eight and 56.97 s with one. Both emitted identical
data rows excluding measurements. One worker remains the default.
Both frontends reported 9,983 Ascent placements, 1,848 matched slots
and 205 warnings with either budget. The warnings identify cooked-out
LODs. The dashboard shows Partial and zero errors. Final headless wall
times were 3.78 and 4.11 s for one and eight workers. The dashboard
reported 4.07 and 4.12 s for extraction in a 180 × 50 terminal.

Replacing the primary package ID scan with one index per container
reduced the same one-worker run from 56.97 to 52.22 s. Peak RSS rose
from 2,421 to 2,461 MiB. The index uses first insertion to preserve
`Array.IndexOf` semantics. The optional segment and cross-container
search order are unchanged. All reported data rows matched.

With the indexed reader, a clean one-worker build took 53.07 s and
peaked at 2,452 MiB. Setting `DOTNET_GCConserveMemory=5` for the same
two-pass check took 56.30 s at 1,372 MiB. A separate four-pass run with
that setting took 106.74 s at 1,361 MiB peak. RSS after each pass was
1,317, 1,321, 1,322 and 1,322 MiB. The 126 output lines excluding measurements matched
across all passes. These observations do not establish a memory bound.
The detached 32 MiB texture check took 45.75–46.15 ms with one worker
and 8.57–8.80 ms with eight. All decoded bytes matched.

The final scheduler overlaps validation with the last provider call in
each batch. On the indexed reader, eight workers took 52.87 s before
and 52.41 s after this change. The final clean Release run with one
worker took 52.21 s including 358 ms mounting, using 55.24 s user and
3.16 s system CPU. The two budgets produced matching data and diagnostics.
These single runs give little evidence of a throughput difference.
Peak RSS was 2,445 MiB with one worker and 2,431 MiB with eight.
The one-worker result was 95 MiB above the published baseline, with
1,356 and 1,359 MiB resident after each pass.

| Two-pass stage totals (seconds) | `7e93a37` | Final, one worker | Final, eight workers |
| --- | ---: | ---: | ---: |
| Levels | 23.95 | 21.49 | 21.59 |
| Meshes | 17.03 | 14.84 | 14.83 |
| Materials | 15.54 | 11.89 | 12.07 |
| Texture metadata | 2.26 | 1.49 | 1.41 |
| Shader inventory and matches | 4.87 | 0.35 | 0.35 |
| Wall time including startup and checks | 66.17 | 52.21 | 52.41 |

The process-wide provider lock remains intentional given the
[reader concurrency risks](#concurrent-reader-access). Platform hash sets
are rebuilt per selection. Total shader inventory and matching time is
small after catalog reuse. There is no program analysis or material evaluation.

#### Prior baseline

The pre-review clean Linux Clang Release run on 13.11 covered 927 worlds in 32 selections twice in one session. Both passes returned 197,937 placements, 23,885 mesh reads, 17,261 materials, 23,551 texture metadata records and 46,744 resource slots matched by platform and archive hash. Counts are per selection and include reuse across selections. The run had zero failed mesh, material or texture reads. Each pass retained 1,029 unavailable LOD occurrences, six unresolved skeletal attachments, three empty convex shapes and two render targets without stored surfaces. Nine pixel formats were sampled. Only selected shader groups and texture surfaces were decoded.

Both passes together took 66.68 s including startup and validation. Mounting took 333 ms. Peak RSS was 2,350 MiB, with 1,546 and 1,550 MiB after each pass. The earlier geometry review measured 2,170 MiB peak. Mesh reading now includes collision and took 9.08 and 8.09 s against the earlier 7.81 and 7.09 s. Reader-thread mesh allocations were approximately 11.1 GiB per pass. Material reads took 8.27 and 7.46 s, texture metadata 1.13 and 1.07 s and shader inventories 2.50 and 2.45 s. Repeated shader inventories are included once per selection. Ascent took 2.01 and 1.38 s in the mounted session.

The optional `texture_checks workers` run used eight distinct 1024² DXT5 top mips selected from Ascent in sorted path order. After closing the provider, the test produced a serial reference and compared every byte of the 32 MiB output in four runs. On Linux Clang Release the one-worker runs took 49.0 and 48.5 ms. The eight-worker runs took 9.3 and 8.8 ms including thread creation. This measures detached surface decoding only. The shared map path inspects metadata and keeps provider access serialized.

The Ascent terminal check matched the CLI's 9,983 placements and 1,848 matched resources. A search for StoneBrickWall exported 20 filtered rows. The dashboard cancelled a repeat request, completed another and exited normally. The cancellation check used a live provider and does not establish a maximum cancellation delay.

### Available LODs and default geometry

**Use LOD0 by default in future consumers.** Every static mesh in the
13.11 cohort had usable LOD0 geometry. Extraction must preserve all
available LODs in source order, their metadata and screen-size thresholds,
and the availability diagnostics for missing buffers. Defer dynamic LOD
selection and automatic simplification until a demonstrated need arises.

Across 927 worlds, the survey deduplicated resources across all 32
selections and counted placements per streamed occurrence, including
instances. Only LODs passing `MeshLOD::available()` counted. Of 242 meshes
with multiple serialized LOD records, 217 had all additional LODs cooked out.

| Available LODs | Unique meshes | Placements |
| ---: | ---: | ---: |
| 1 | 13,654 | 197,394 |
| 2 | 16 | 119 |
| 3 | 5 | 24 |
| 4 | 4 | 400 |
| **Total** | **13,679** | **197,937** |

Only 25 meshes had multiple available LODs. Two windows and two light
fixtures accounted for 400 of their 543 placements (73.7%). Just 138
placements were in sublevels named for vistas, a rough proxy for distance.
None of the 25 meshes exceeded 25 m on any local bounding axis.

**Haven (Triad)** had one available LOD on all 901 meshes. In
`Triad_Art_Vista`, `Vista_2_MountainsA` spanned 3.81 km in local bounds
with just 82 triangles. Mountains B and C were two-triangle planes.
The nine basalt formations in `Triad_Art_Basalt` accounted for 215
placements. The mountains, both RockCliff meshes and all nine basalt assets had only
one serialized LOD.

### Mesh validation and cost

Linux Clang Release on 13.11.00.6022148. Run the [cohort command](../development/setup.md#local-discovery)
with one session and one live selection at a time. Counts include all
serialized streams. Resources are unique **within** a selection.
Paint counts component LOD colour overrides. Available LODs contribute
triangles once each, independent of instance count.

| Selection | Placements | Source instances | HISM components | Paint | Meshes | Partial meshes | Available LODs | Triangles |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Ascent | 9,983 | 6,136 | 7 | 682 | 1,237 | 205 | 1,250 | 860,640 |
| Summit (Plummet) | 10,049 | 5,508 | 1,126 | 160 | 1,375 | 6 | 1,380 | 1,153,982 |
| Corrode (Rook) | 9,633 | 3,356 | 945 | 1,111 | 1,215 | 21 | 1,215 | 1,244,113 |
| Split (Bonsai) | 10,998 | 5,666 | 43 | 353 | 1,256 | 54 | 1,256 | 709,163 |

Both passes covered 927 world packages in 32 selections. Each returned
197,937 placements including 108,509 source instances and 11,418 component
LOD paint buffers. Template recovery added 21,716 placements and 347 mesh
reads to the original 176,221 placements and 23,538 reads. The expanded
set had 23,885 reads, zero failures, 1,026 partial resources and 23,991 available
LODs containing 36,957 sections, 21,622,282 vertices and 16,951,512
triangles. There were 21,684 inherited non-null mesh links, 15,682
nonempty inherited override arrays and 34,057 HISM cluster nodes.
18 components had cull settings and 20,464 had visibility or main pass tags.
One NPEV2 main index buffer proved 32-bit. Six skeletal
attachment issues remained per pass.

A one-off check matched the serialized section count, ordered section
fields and MaxDeviation in each affected package and inspected the next
two UE booleans. All 1,007 original omissions and 22 additional occurrences
had bIsLODCookedOut and bInlined set on both passes. UE 5.3.2
`Engine/Private/StaticMesh.cpp:757–769` skips both inline and external
buffer serialization in this case. There were 1,023 two-LOD mesh reads
missing LOD1 and three three-LOD reads missing LOD1 and LOD2, covering
217 distinct affected paths. Every mesh had usable LOD0. Production now exposes the cooked-out flag
separately from stripped, empty and missing bulk data.

**Original performance baseline.** Geometry took 10.01 and 9.44 s,
about 2,350 and 2,490 mesh reads/s. Reader-thread managed allocations
during mesh calls totalled about 15.2 GiB per pass, including CUE4Parse
decoding. These cumulative figures exclude native arrays and allocations
on other threads. Peak RSS was 2,150 MiB. RSS after releasing the last
selection was 1,210 and 1,202 MiB without forced collection.

**After review.** On a clean Release build, 23,885 mesh reads took
7.81 and 7.09 s for geometry, about 3,060 and 3,370 reads/s.
Ascent geometry took 413 and 358 ms. Reader-thread managed mesh
allocations were about 10.6 and 10.7 GiB. The cohort process peaked at
2,170 MiB and retained 1,158 and 1,166 MiB RSS after each pass.
Allocation volume dropped, while peak RSS stayed close to the original
measurement. The graph and native buffers belong to one selection at a
time. RSS includes managed heap capacity and allocator retention.

Three alternating fresh processes per front end originally read Ascent with
`--map`. Application timings were 4.16, 4.14 and 3.97 s headless and
4.19, 3.93 and 3.91 s in a 140×38 pseudo-terminal. Counts matched and
the difference was within run-to-run variation. In another session the
dashboard discovered maps, selected Ascent, switched pages during geometry
in 8 ms, showed cancellation after 38 ms, repeated successfully in 2.55 s
and quit during another open. These are observations, not latency bounds.
A single synchronous provider operation can delay cancellation.

### Release CPU profile

Run with the [local cook environment](../development/setup.md#local-discovery).
The workload includes mounting, traversal, geometry, native validation
and disposal across two passes. Keep the executable, libraries and .NET
perf map available while reading the recording.

```sh
DOTNET_PerfMapEnabled=3 perf record -N -F 499 -e cycles:u --user-callchains \
    --call-graph fp -o /tmp/unweave.perf -- build/clang-release/tests/asset_cohort
perf report --stdio --children -g graph,1,caller --sort dso,symbol -i /tmp/unweave.perf
perf script -F period,ip,sym,dso -i /tmp/unweave.perf
```

Shares are percentages of sampled user cycles across threads. Self charges
the leaf. Inclusive counts a function once per sampled stack containing it,
including the leaf. Inclusive rows overlap. For anonymous double-mapped JIT
code, resolve the raw instruction addresses from perf script against the
start and size in `/tmp/perf-<pid>.map`, combine tiers by method and weight
each stack by its sample period. Optimized code may inline methods or omit
frame pointers, especially across native transitions. Treat inclusive
shares as observed stacks. Some CoreCLR and libc symbols were unavailable.

| Function | Self without reuse | Inclusive without reuse | Self with weak reuse | Inclusive with weak reuse |
| --- | ---: | ---: | ---: | ---: |
| CUE4Parse AbstractFileProvider.LoadPackage | 0.12% | 24.92% | 0.03% | 22.06% |
| IoPackage.ReadRealm | 8.67% | 10.45% | 6.91% | 9.03% |
| FileProviderDictionary.FindPayloads | 2.44% | 5.73% | 1.61% | 5.31% |
| FStaticMeshVertexBuffer constructor | 1.37% | 5.62% | 1.60% | 7.23% |
| Oodle newlz_get_array_huff | 7.93% | 7.95% | 8.28% | 8.29% |
| Bridge.Fill | 0.30% | 0.53% | 0.32% | 0.64% |
| Native receive_scene | 0.07% | 0.17% | 0.09% | 0.22% |

Both profiles covered the expanded selection with matching counts and no
lost samples (about 27,000 without reuse and 22,000 with reuse). The total sampled workload changes with reuse, so a larger
share alone does not establish a regression. Oodle accounted for about
21% self across its library. The native test executable including asset
code accounted for about 1%. The low cost of bridge copies supports keeping
the current batched, native-owned buffers.

The original IoPackage reader scanned container package IDs during
ReadRealm. See the [indexed lookup comparison](#follow-up-validation).
A trial retaining 512
recent small packages via strong references reduced managed mesh
allocations by a further 10% but showed no consistent throughput improvement and could keep
transitive dependency graphs alive. Only weak reuse remains.

### Full map cohort

The following traversal baseline predates mesh extraction.
[Optional Linux check](../development/setup.md#local-discovery), Clang Release,
13.11.00.6022148, project-local Paks. One session, two sequential passes,
one native scene at a time. Start with the conventional root worlds, then
read each still-uncovered package separately. Engine Entry and
Duality_Mode_Alt4 were the two standalone checks. The 925 packages in
`Content/Maps`, Range's LiveStory world and Engine Entry account for all
927 mounted `.umap` files. No assumption about runtime activation is required.

Both passes produced the same counts across 32 selections. Per pass there
were 962 level occurrences, 930 stream links, 147,323 actor records, 194,294
components and 26,641 attachments. Totals include shared and repeated levels.
Each selection's unique count uses the full world path.

- **Streams** gives total, nested and cross-container edges. All serialized
  stream transforms were identity. No cycle or missing target was found.
- **Links** gives attachments and maximum depth in parent edges.
  **Flags** gives components with absolute channels and named attachments.
  Each named attachment lacked a world transform and produced one issue.
  There were no other issues, unsupported actor types, missing roots referenced
  by actors, broken parent links, duplicate actor indices or null stream slots.
- **Excluded** gives null actor slots and directly actor-owned non-component
  exports. The latter included models, bookmarks, navigation configuration,
  attribute sets and sequence settings. They are excluded from component
  totals. Unlisted actor exports inspected in the audit were class defaults.
- **ms** and **MiB** give first/second pass traversal time and process RSS
  just after the call with the result live. These are sequential samples,
  not incremental memory per world. Measurements include lazy imports and JIT,
  exclude result checks and use no forced collections.

| Selection | Unique/occurrences | Streams | Actors | Components | Links | Flags | Excluded | ms | MiB |
| --- | --- | --- | ---: | ---: | --- | --- | --- | --- | --- |
| AbilityDraft | 69/69 | 68/0/0 | 5293 | 6073 | 745/2 | 0/0 | 89/264 | 886.1/288 | 568/1082 |
| Ascent | 44/44 | 43/0/1 | 7099 | 9621 | 1481/3 | 0/0 | 81/381 | 955.3/350 | 584/1212 |
| Split (Bonsai) | 51/51 | 50/0/1 | 8579 | 11795 | 1853/3 | 0/0 | 151/509 | 829.8/435.6 | 608/1314 |
| Canyon | 35/35 | 34/0/1 | 6160 | 8252 | 1114/3 | 0/0 | 52/352 | 417.5/272 | 617/1207 |
| Duality | 45/45 | 44/0/1 | 7174 | 9560 | 1464/3 | 0/0 | 90/589 | 366.6/248.6 | 598/1238 |
| Skirmish_A | 13/13 | 12/0/0 | 569 | 669 | 60/2 | 0/0 | 19/43 | 43/46.8 | 598/936 |
| Skirmish_B | 13/13 | 12/0/0 | 574 | 665 | 57/2 | 0/0 | 19/38 | 47.1/32.4 | 598/936 |
| Skirmish_C | 13/13 | 12/0/0 | 621 | 712 | 57/2 | 0/0 | 19/41 | 43.6/34.2 | 614/936 |
| Skirmish_E | 13/13 | 12/0/0 | 589 | 665 | 60/2 | 0/0 | 17/30 | 40.5/33.5 | 610/936 |
| Skirmish_D | 13/13 | 12/0/0 | 580 | 655 | 41/2 | 0/0 | 17/34 | 37.6/36.8 | 627/936 |
| Foxtrot | 38/38 | 37/0/1 | 6294 | 7804 | 860/3 | 0/0 | 81/389 | 191.8/125.7 | 629/936 |
| HURM_Alley | 20/20 | 19/0/0 | 2916 | 3624 | 578/3 | 0/0 | 22/164 | 93.3/143.1 | 629/910 |
| HURM_Bowl | 22/22 | 21/0/0 | 3507 | 4234 | 430/3 | 0/0 | 27/134 | 78.8/64.2 | 629/910 |
| HURM_Helix | 23/23 | 22/0/0 | 3608 | 4314 | 409/3 | 0/0 | 42/109 | 183.2/157.5 | 675/936 |
| HURM_HighTide | 22/22 | 21/0/0 | 3718 | 4561 | 512/3 | 1/0 | 29/176 | 241.4/240.4 | 645/887 |
| HURM_Yard | 18/18 | 17/0/0 | 2893 | 3613 | 451/3 | 0/0 | 39/100 | 53.2/50.2 | 645/891 |
| Infinity | 41/42 | 41/1/1 | 8055 | 10253 | 1176/3 | 0/0 | 52/238 | 305.1/296.5 | 653/849 |
| Init | 1/1 | 0/0/0 | 3 | 2 | 0/0 | 0/0 | 2/2 | 0.1/0.1 | 653/849 |
| Jam | 40/40 | 39/0/1 | 5973 | 8665 | 1593/3 | 0/0 | 58/223 | 251/254.8 | 618/805 |
| Juliett | 42/42 | 41/0/1 | 7399 | 9614 | 1234/3 | 6/0 | 48/256 | 155.4/146.3 | 618/773 |
| MainMenuV2 | 1/1 | 0/0/0 | 11 | 32 | 22/4 | 0/1 | 1/2 | 48.1/46.1 | 641/773 |
| NPEV2 | 53/66 | 65/13/0 | 11061 | 14163 | 2065/3 | 3/3 | 175/1001 | 642/619.7 | 769/764 |
| Pitt | 41/41 | 40/0/1 | 7787 | 9488 | 907/3 | 0/0 | 70/325 | 441.4/438.5 | 734/727 |
| Summit (Plummet) | 37/37 | 36/0/1 | 8408 | 10866 | 1507/3 | 0/0 | 39/303 | 573.1/558.6 | 787/772 |
| Port | 37/37 | 36/0/1 | 10072 | 11921 | 1134/3 | 16/0 | 300/397 | 338.6/333.2 | 715/700 |
| Range | 45/45 | 44/0/0 | 6349 | 8490 | 1062/4 | 0/1 | 91/651 | 382.5/460.8 | 731/729 |
| RangeV2 | 46/46 | 45/0/1 | 5448 | 7231 | 818/4 | 0/1 | 91/526 | 294.8/277.6 | 704/699 |
| CharacterSelectPersistentLevel | 3/3 | 2/0/0 | 104 | 115 | 12/1 | 0/0 | 7/10 | 11.2/11.2 | 704/699 |
| Corrode (Rook) | 55/55 | 54/0/1 | 8493 | 11355 | 1710/4 | 0/0 | 148/271 | 191.4/174.1 | 709/699 |
| Triad | 52/52 | 51/0/1 | 7976 | 15227 | 3209/3 | 0/0 | 150/452 | 387.3/364.7 | 1046/1073 |
| Entry | 1/1 | 0/0/0 | 3 | 7 | 0/0 | 0/0 | 2/1 | 0.2/0.2 | 1046/1073 |
| Duality_Mode_Alt4 | 1/1 | 0/0/0 | 7 | 48 | 20/2 | 0/0 | 1/1 | 3.5/3.5 | 1046/1051 |

**Timing and retention.** Hosting took 36 ms, provider initialization 166 ms,
mounting 345 ms and discovery 97 ms. A first virtual Init package read
took 287 ms before traversal. Instrumenting `LoadVirtualPaths` separately
showed one call per session (274–294 ms across runs). The summed traversal
times were 8.53 s and 6.54 s. RSS was 434 MiB after warm-up and 1,046/1,051
MiB after releasing the last scene in each pass. Peak process RSS was
1,350 MiB. The second pass rose to 1,314 MiB at Bonsai, then fell to
699 MiB at Rook before Triad. In a separate run, `GC.GetTotalMemory(true)`
before the final standalone check in each pass reported 247,280,008 and
247,280,448 bytes. This suggests stable live managed storage after warm-up.
Two passes do not establish a long-run memory bound.

**Streaming and attachments.** Infinity repeats Infinity_Lighting and
NPEV2 repeats 13 levels through nested references. Thirteen selections
cross to AuxiliaryZones in chunk 10, including Plummet and Rook from
chunk 1 and Bonsai from chunk 2. RangeV2 also crosses to the LiveStory
world in chunk 1. Rook's AmbientAudio child actor in Rook_Art_VFX reaches
four parent edges. Plummet's medical hologram beam and Bonsai's spawn
barrier minimap each reach three. No unsupported or unresolved links
occurred on those three maps.

**Absolute flags.** All 26 flagged components retained their specified
channels, following UE 5.3.2 `Engine/Private/Components/SceneComponent.cpp:570–596`.
Of these, 22 had no attachment parent. Three NPEV2 teleporter arrows use
all absolute channels, including TeleporterAirlock at (55230, −12120, 1211.383)
cm. Port_Mode_Alt8's SM_Port_Snowflakes_2 keeps (−5555, 1111, 111) cm
and unit scale despite a parent at (−5555, 1111, 1611) scaled (300, 150, 30).
Its rotation remains relative. No non-identity stream or named static
mesh socket was available to validate against this cook.

**Skeletal attachments.** The menu's Magazine_Main, two Root links and a
Knife1 child in NPEV2, and R_Hand on each Range dummy all have skeletal
parents. `Engine/Private/Components/SkinnedMeshComponent.cpp:2686–2730`
uses the current bone transform for a socket or matching bone. Keep
the relative transform, parent and original socket name. Leave world
unset until pose information is available. The Knife1 child also depends
on an unresolved Root. These six issues describe unsupported pose recovery,
not missing components.

### Discovery costs and ownership

- **Mounting.** Work scales with container and index metadata, mappings
  and configuration reads. Discovery does not decompress the 31.9 GiB
  payload set. `AbstractFileProvider.LoadVirtualPaths` took 283–297 ms in
  three instrumented runs scanning files and processing plugin metadata.
  Physical enumeration does not use aliases. The provider runs this once on
  the first virtual lookup in each session.
- **Transfer.** Scan each reader's file entries once, using span lookup in
  `GameFile.UePackageExtensionsSet` to avoid caching name and extension
  strings. Encode matching paths directly into a reusable 512 KiB buffer
  alongside 4,096 rows. The buffer can grow for an exceptionally long
  single path. The snapshot took 72 callbacks versus 28 previously. This
  trades a few dozen calls for eliminating per-container file arrays,
  a byte-count pass and temporary storage proportional to the largest
  container. Instrumented discovery allocations on the managed calling
  thread fell from 90,273,920 to 594,416 bytes.
- **Native result.** For F files, P packages, C containers and M game maps,
  the scan and transfer are linear in F plus path data. Deterministic
  ordering costs O(C log C + P log P + M log M) string comparisons at worst,
  with packages sorted independently per container. Long shared prefixes
  increase comparison cost. Sorting took about 40 ms. Native memory is
  linear in records and retained path bytes. Owning strings keep results
  valid after close. Only the small map subset duplicates path contents.
  Keep an inventory for repeated queries instead of calling discovery
  repeatedly. There is no second persistent index or parallel sort.
- **Reader lifetime.** At the pin, `IoStoreReader.Dispose` closes UCAS
  partitions while `FIoStoreTocResource` retains its TOC archive.
  `CookProvider.RegisterVfs` constructs the stock readers directly, tracking
  TOCs and streams pending successful registration. This also propagates
  failures without rescanning the directory. The Linux test checks
  `/proc/self/fd` between sessions. Four consecutive scans went from 15
  open TOCs after each close to zero. A separate 12-scan process reached
  about 713 MiB peak RSS by scan five, with no higher peak observed at
  subsequent discovery samples. Runtime and allocator retention mean that
  process memory need not return to its startup size on close.

**Leak checks.** Valgrind Memcheck 3.25.1 with descriptor tracking found
no remaining cook descriptors after the fix. It reported 1,470 definitely
lost bytes in seven CoreCLR/JIT allocation stacks, the same total as the
input-error test without a mount. The full scan also reported 14,913
possibly lost bytes. Undefined-value checking was disabled under Memcheck.
Clang ASan and UBSan ran separately with leak checking disabled. An earlier
LeakSanitizer input-error run reported 58,546 bytes in .NET and ICU frames.
These checks do not establish leak freedom for the hosted runtime.

## Concurrent reader access

The locally cached CUE4Parse `1.2.2.202612` NuGet manifest targets `net10.0` and identifies source commit `f2add6564b4b0b0a2e94bec24cdcee25d5281b9c`. This makes it a useful starting point for the recovered cook. Recheck the following if a different revision or reader is selected.

| Source observation | Implication |
| --- | --- |
| [AbstractVfsFileProvider](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/FileProvider/Vfs/AbstractVfsFileProvider.cs#L252-L355) sets a reader concurrency flag and uses tasks for mounting/key submission. Several registries use concurrent dictionaries. | Allow initialization to finish before publishing the session. Do not mutate mounts, keys or mappings during access. Internal parallelism already contributes to CPU use. |
| [IoStoreReader](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/IO/IoStoreReader.cs#L257-L269) conditionally clones partition readers and uses positional reads. | Parallel chunk reads have a plausible path when the selected backend supports independent access. |
| [FStreamArchive and random access variants](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Readers/FStreamArchive.cs#L30-L161) can reopen a file, delegate cloning or reuse the same stream. The file-handle implementation uses positional RandomAccess.Read. | Check the concrete stream and method. A clone can still share mutable position. |
| [IoPackage export processing](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/IoPackage.cs#L435-L460) constructs lazy exports, resolves references, clones the asset archive, deserializes and calls PostLoad. | Safe independent block reads alone do not establish safety of recursive object loading or shared lazy state. |
| [OodleHelper](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/Compression/OodleHelper.cs#L27-L57) holds a static instance and can dispose it on replacement. Initialization can try a download. | Initialize once from a configured local library, fail clearly if unavailable and avoid replacement during use. |

**Initial policy.** One caller at a time enters the mounted provider. Finish managed traversal for each batch before handing it to native workers. They can process it while the provider reads the next batch. Do not create a provider per worker by default.

If provider time dominates a representative run, inspect the chosen file/codec path and compare serial reads with bounded concurrent reads of disjoint chunks, repeated reads of one chunk and packages sharing imports. Check identical bytes or decoded identities, failures, memory and elapsed time. Keep mutable lifecycle operations exclusive. Enable only the path whose semantics and measurements justify it. No live concurrency test has been run for this proposal.

## Extraction requirements for milestone 1

**CUE4Parse core.** The [pinned source](https://github.com/FabianFG/CUE4Parse/tree/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse) and retained 13.11 examples support a narrow projection of selected UE records and bulk data. The [managed build](../development/setup.md#managed-build) applies a pinned patch to that source. The [format investigation](legacy-knowledge-recovery.md) gives wire layouts, equations and fixture paths. Below, stock means a typed member or reader in this revision. Raw means inspection of already deserialized `UObject.Properties` or `FStructFallback.Properties`, usually via `TryGetValue` or a specific `FPropertyTag`. Custom means additional interpretation or binary decoding in native asset.

### What actually changed in the reference builds

- **Core.** `../val-viz-lab/tools/extractor/HeadlessExtractor.csproj` references CUE4Parse 1.2.2.202612 even when the converter is overridden. The retained `tools/extractor/bin/Release/net10.0/CUE4Parse.dll` and cached NuGet `lib/net10.0/CUE4Parse.dll` have identical SHA-256 `adc704af1e188e13d178b51cdef45737a574f199112d22e47f373e5099d77d7b`. The NuGet manifest pins `f2add65`. No core modification was found in that build. The separate local MCP checkout at `cb909733` is a different revision. The comparison used its Git objects at the NuGet pin.
- **Conversion.** Comparing the upstream tracked files at that pin with `local-assets/19r8-basaltb-provenance/scratch/converter`, `local-assets/19r9-rook-placement/scratch/converter` and `build/audit-t19-identity/converter` in the old checkout found the same three changed files. `CUE4Parse-Conversion.csproj` made .NET settings and dependency versions explicit and replaced the core project reference with the pinned NuGet package. `Writers/Gltf/Gltf.cs:163` passed an annotation flag for a StaticMeshDto owner. `GltfMaterialExporter.cs` included that flag in the material cache key and wrote the loaded material's `GetPathName()` to `valvis_source_material_path` in glTF extras when enabled. No geometry, shader or texture decoder change was needed for that tag.
- The custom package-store, frozen-image and member readers were in the **consumer** (`tools/extractor/ShaderMapProbe*.cs` and `FrozenMaterialShaderMembership.cs`). Keep the section's source export and component override directly. The new project has no reason to recreate the glTF tag, converter cache change or conditional build.

### Upstream Conversion and selective reuse

**Keep the proposed core pin.** The [comparison from f2add65 to 7d38ec3](https://github.com/FabianFG/CUE4Parse/compare/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c...7d38ec367ee22a43cdb01c76df539a33fa8a819b) covers 28 commits through 15 December 2026. [ExportSession.cs](https://github.com/FabianFG/CUE4Parse/blob/7d38ec367ee22a43cdb01c76df539a33fa8a819b/CUE4Parse-Conversion/ExportSession.cs), world traversal and component projections already exist unchanged in the **Conversion source** at the NuGet core pin. The core package alone does not include Conversion. This comparison concerns source capabilities. No new cook or performance test was run.

| Capability at both revisions | Useful in memory | Limits for extraction |
| --- | --- | --- |
| [WorldDto](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse-Conversion/Dto/WorldDto.cs), WorldParseContext and [SceneExporter](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse-Conversion/Exporters/SceneExporter.cs) | Public WorldDto loads persistent actors and streaming world references. Its internal context reuses components by package index and connects child components and attached actors. | StreamingLevel retains the world and persistence flag, dropping LevelTransform. The exporter references sublevels and queues those marked persistent, initially always-loaded and persistent classes. The optional filter can change selection. Traverse core references once to retain every selected occurrence and diagnose failed loads. |
| [ComponentDto](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse-Conversion/Dto/ComponentDto.cs) and scene asset collection | ISM including derived HISM uses GetInstances() and copies transforms. Mesh components retain OverrideMaterials and the scene exporter discovers override assets. Directional, point, spot and rect lights have specialised projections using core helpers such as GetLightColor(). | Use core arrays and these helpers directly. Keep slot nulls, per-LOD paint, source indices, custom floats, reorder and lighting data. Keep raw light values and units, sky/fog properties and registry joins independently of exported light values. |
| [MeshDto](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse-Conversion/Dto/MeshDto.cs) and [static LOD conversion](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse-Conversion/Dto/MeshLodDto.StaticMesh.cs) | Public StaticMeshDto processes render LODs, UVs, colours and optional Nanite data. LandscapeMeshDto accepts a proxy or component and can generate geometry without a writer. For spline positions, core already exposes USplineMeshComponent.CalcSliceTransform. | Prefer core buffers for ordinary meshes to avoid repacking and section filtering. Try the specialised constructors before writing landscape or Nanite reconstruction if needed. Keep original material and placement links. Spline conversion deforms positions while leaving normals unadjusted. |
| [TextureDecoder](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse-Conversion/Textures/TextureDecoder.cs) | DecodeMip returns CTexture directly and has a virtual tile path. Public BCDecoder methods such as BC4 accept spans, allowing a caller-owned output buffer. Evaluate these before adding a second codec. | Keep the source mip and sampling metadata. DecodeMip does not use its zLayer argument here. Its single image result cannot establish complete VT layer or slice recovery. BC5 restores blue, which matters for channel preservation. |
| [ExportSessionCache](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse-Conversion/ExportSessionCache.cs) and [MaterialParameters](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse-Conversion/Materials/MaterialParameters.cs) | ReadParameters and ResolveMaterial cache by asset and depth. The PBR result uses name, suffix and fallback rules for conventional channels. | Suitable for an approximate preview only. Retain full typed overrides, parent and resource identities, indexed defaults, uniform expressions and shader membership from core for actual resolution. |

**Session scope and concurrency.** RunAsync writes exports under a base directory and reports completed and queued exporters through IProgress. Add deduplicates ObjectPath ignoring case. Scene collection also shares mesh references. These keys prevent duplicate writes but cannot identify a placement or a physical cook. The parallel GetDependencies prepass runs for attached materials on glTF/USD exports and prioritises textures for saved-path reuse. It does not compute the entire package or shader dependency graph. Keep the existing native run function and counters.

MaxDegreeOfParallelism bounds exporter work. Concurrent queues, lazy material cache entries and the streaming filter semaphore protect specific session operations. They provide no general guarantee for shared provider traversal. The upstream IoStore changes include deferred chunk lookup after TOC decryption. Keep mounting exclusive, serialize provider calls and process detached batches in parallel as above.

**Upgrade triggers.** Upstream adds encrypted TOC section and Zen inline bulk/cell handling. The material and build-registry changes examined target other games. No corresponding gap is established for the 13.11 cook. Revisit the pin if a required container uses those layouts. If adopting Conversion, compare the newer BC decoders first. [Upstream DecodeBytes](https://github.com/FabianFG/CUE4Parse/blob/7d38ec367ee22a43cdb01c76df539a33fa8a819b/CUE4Parse-Conversion/Textures/TextureDecoder.cs#L339-L349) reports RGBA instead of BGRA for BC4/5 alongside decoder changes. Check returned bytes and format together on AO and normal inputs before choosing a matched core/Conversion revision. No speedup or pin-specific colour defect is assumed.

### Opening a cook and following references

Use `DefaultFileProvider` with `VersionContainer(GAME_Valorant, DesktopMobile)`, matching `FileUsmapTypeMappingsProvider` and local codec support. Set **`ReadShaderMaps = true` before material deserialization** for resource-bearing reads. The auto-property on `AbstractFileProvider` defaults to false. Enabling it after a lazy export has already materialized cannot populate that object retroactively. Configure once for the session, initialize, submit required keys, finish `PostMount` and defer `LoadVirtualPaths` until virtual lookup is needed. Do not mutate provider options from concurrent calls.

| Information | Stock entry point | Additional work and data to keep |
| --- | --- | --- |
| Mounted files and packages | `Files`, `FilesById`, `MountedVfs`, `GameFile.CreateReader`, `LoadPackage(GameFile)`, `FIoStoreEntry.Vfs/ChunkId` | Keep physical origin and exact package/export identity. Do not use a case-folded filename as the sole key. Follow imports, referenced objects and soft paths through all mounts including Engine and global data. |
| Package dependencies | `FIoContainerHeader.PackageIds/StoreEntries`, `FFilePackageStoreEntry.ImportedPackages`, `IoPackage` lazy exports and imported packages | Pair by table position. Distinguish optional segments, redirects, missing packages and a loaded package with no matching export. Resolve nested objects by outer path, not a first match. A package dependency is broader than an object reference. |
| Levels | `UWorld.PersistentLevel/StreamingLevels`, `ULevelStreaming.WorldAsset/PackageName/LevelTransform`, `ULevel.Actors` | Follow the world graph, retain each stream occurrence and transform. Include art, lighting, sky and referenced build data according to selection. Discovering a file by suffix does not make it active. Use a recursion guard without collapsing distinct placements of the same level. |
| Actor graph | `AActor`, `USceneComponent.AttachParent`, `UObject.Template`, `GetPathName()`, `FPackageIndex.ResolvedObject/TryLoad` | Inspect RootComponent, attachment children, socket, visibility, mobility and absolute transform flags in property tags where needed. Include owned components and attached actors once per occurrence. Resolve light actors through their component references. Preserve the distinction between actor instances, templates and class defaults. |

Relevant source under the pin is `FileProvider/AbstractFileProvider.cs`, `UE4/Assets/IoPackage.cs`, `UE4/Objects/Engine/{UWorld,ULevel,ULevelStreaming}.cs` and `UE4/Assets/Exports/Component/USceneComponent.cs`. The retained control is `SceneExporter.cs::EnumerateStreamingLevels`. Ascent's 43 discovered map packages and the persistent plus 15 art levels describe different scopes.

**Read local tags when presence matters.** At the pin, [UObject.cs](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports/UObject.cs#L347-L401) adds a tag even for a mapped unversioned zero. Unknown nonzero fields throw, while unknown zero fields can be logged and skipped. [PropertyUtil](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports/UObject.cs#L595-L646) takes the first matching name and requires a successful conversion. Keep its global template search off. For an override, inspect local tags by name and ArrayIndex, distinguish absent, explicit null/zero and malformed, then follow the correct template or parent link only as appropriate. This also handles repeated RuntimeEntries in `X/CookedTextureEvidence.cs:101–106`. A mapping failure makes absence unreliable.

**Capture partial reads.** [AbstractUePackage](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/AbstractUePackage.cs#L85-L122) logs deserialization exceptions by default and can leave a populated prefix. Register a process-wide diagnostic sink through `CUE4ParseLog.UseLogger` before mounting. Associate errors with the active request and reported export where known. Strict `Globals.FatalObjectSerializationErrors` can help in tests but cannot catch failures swallowed inside the material readers. Check actual mounted origins and a known export after key submission. Use [the existing source key](legacy-knowledge-recovery.md#source-locations-and-conventions) for X, L and RT paths. The local snapshot under `L/cache/riot/1559405B13B67E2B/containers` has 14 PAKs and 15 UTOC/UCAS pairs including globals. Supply this directory explicitly to the equivalent of `X/ExtractorContext.cs::Open`. Its default points elsewhere.

### Scene, textures and built lighting

Paths here are under [UE4/Assets/Exports](https://github.com/FabianFG/CUE4Parse/tree/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports) unless indicated. The public native result should expose the usable data and identity of its source. Preserve raw payloads only where they provide information the typed reader cannot convey.

| Category | Stock access | Raw inspection or custom handling |
| --- | --- | --- |
| Static meshes | `UStaticMesh.RenderData.LODs`, `StaticMaterials`, `Materials`, `BodySetup`, `FStaticMeshRenderData.ScreenSize/bLODsShareStaticLighting/NaniteResources` | Inspect `LightMapCoordinateIndex` on the mesh with property presence. Preserve LOD availability and collision LOD. Read simple AggGeom elements and trace flags from BodySetup, and BodyInstance/profile overrides from the component. Report undecoded complex data separately. |
| Render streams | `FStaticMeshLODResources.Sections/PositionVertexBuffer/VertexBuffer/ColorVertexBuffer/IndexBuffer`, `FRawStaticIndexBuffer`, `FStaticMeshVertexBuffer.UV` | Keep original section ranges, slot and vertex order. Buffer values are widened to uint. See [source width](#source-index-width). Each `FStaticMeshUVItem` holds Normal[0] and [2] for tangent X and Z plus UV[] for all channels. Keep handedness, NumTexCoords and precision flags. Main, reversed and depth indices have different roles. |
| Overrides and paint | `UStaticMeshComponent.GetStaticMesh()`, `UMeshComponent.OverrideMaterials`, `LODData[].OverrideVertexColors/PaintedVertices/MapBuildDataId` | Preserve explicit null slots and inherited mesh references, source colour stream and per-LOD override separately. PaintedVertices are distinct from the indexed render colour buffer. Do not flatten every instance into a new mesh. |
| ISM and foliage | `UInstancedStaticMeshComponent.PerInstanceSMData[].TransformData`, `PerInstanceSMCustomData`, `GetInstances()` and cull distances. `UFoliageInstancedStaticMeshComponent` derives through `UHierarchicalInstancedStaticMeshComponent` with `SortedInstances`, `NumBuiltInstances` and `ClusterTree`. `AInstancedFoliageActor.FoliageInfos` is another possible ownership path. | Read NumCustomDataFloats, InstanceReorderTable and random seed information where serialized. Preserve source index, transform, flat custom values and stride, ordering and component identity. Avoid duplicate instances reached by both actor and component. Do not assume full editor foliage metadata survives. |
| Image payloads | `UTexture.Format/PlatformData/SRGB/Filter/LODGroup/CompressionSettings`, `UTexture2D.AddressX/AddressY`, `GetMip`, `GetFirstMipIndex`, `FTexturePlatformData.Mips`, `FTexture2DMipMap` and `UE4/Assets/Objects/FByteBulkData.Data/TryCreateReader` | Record dimensions, first serialized mip, actual ordinal, slices/faces, pixel format, resident payload and missing bulk. Inspect LOD bias, streaming and address overrides where present. Request explicit levels and verify returned dimensions. Distinguish encoded bytes from a decoded view. Keep sampler source on the material occurrence. |
| Scene lighting | `UDirectionalLightComponent`, `USkyLightComponent`, `UExponentialHeightFogComponent`, `UMapBuildDataRegistry.LightBuildData/ReflectionCaptureBuildData` | Read actual actor/component properties, cubemap references, raw colours and units. Inspect post-process Settings and override flags via fallback structures. Preserve missing versus default values. The legacy `LightingExtractor.cs` uses typed and property paths. |
| Baked lighting | `BuildData/UMapBuildDataRegistry.cs`, `MeshBuildData[guid]`, `FMeshMapBuildData.LightMap/ShadowMap/PerInstanceLightmapData` | Keep level/registry, component, LOD and GUID. `FLightMap2D` exposes Textures, VirtualTextures, SkyOcclusionTexture, AOMaterialMaskTexture, ShadowMapTexture, ScaleVectors, AddVectors, CoordinateScale/Bias, bShadowChannelValid and InvUniformPenumbraSize. Keep the independent mesh shadow map too. |

### Source index width

[FRawStaticIndexBuffer.cs:16–39](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports/StaticMesh/FRawStaticIndexBuffer.cs#L16-L39) reads a local `is32bit`. [FRawIndexBuffer.cs:7–18](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports/StaticMesh/FRawIndexBuffer.cs#L7-L18) converts ushort input to uint and stores uint input directly. Both yield the same public buffer. Even [upstream](https://github.com/FabianFG/CUE4Parse/blob/master/CUE4Parse/UE4/Assets/Exports/StaticMesh/FRawStaticIndexBuffer.cs) uses a local flag. There is no property tag for this native stream. For external LODs [FStaticMeshLODResources.cs:127–152](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports/StaticMesh/FStaticMeshLODResources.cs#L127-L152) consumes the bulk locally and skips the metadata copy. UE 5.3.2 `RT/Engine/Private/RawIndexBuffer.cpp:417–441` serializes width before the bytes, a separate expansion hint afterwards and count/width in metadata.

The review confirmed that both SetIndices overloads end in a uint array.
Neither the expansion hint nor the skipped external metadata is retained.
Stock projections cannot distinguish two encodings of the same small
indices. The pinned patch copies the serialized flag into `SourceBits`
before conversion. A synthetic check of the built reader returned 16
and 32 respectively for the same triangle (0, 1, 2), and 32 for
(0, 1, 65536). The real cohort includes a 32-bit NPEV2 main buffer.

### Placement and registry joins

**Attachments.** [USceneComponent.GetAbsoluteTransform](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports/Component/USceneComponent.cs#L83-L101) passes an empty socket name and walks ancestors while socket lookup can already include parent transforms. Read `AttachSocketName` and `bAbsoluteLocation/Rotation/Scale` from tags. Resolve named static sockets through `UStaticMesh.Sockets → UStaticMeshSocket` (SocketName, RelativeLocation, RelativeRotation, RelativeScale). In UE multiplication order compose child relative with parent socket world once, then replace each absolute channel with the child's corresponding input. See `RT/Engine/Private/Components/SceneComponent.cpp:570–596` and `StaticMeshComponent.cpp:1234–1267`. Test a three-deep attachment, rotated socket and one absolute channel. Report unresolved named sockets.

**Registry selection.** Read `MapBuildData` and `bIsLightingScenario` from level tags (`RT/Engine/Classes/Engine/Level.h:530–547`). After checking render LOD count against component LODData when lighting is unshared, UE prefers an override, then the active scenario's registry when available, otherwise the owner's level registry. Preserve alternatives when activity is unknown. See `RT/Engine/Private/Components/StaticMeshComponent.cpp:620–665`. [FStaticMeshComponentLODInfo.cs:75–85](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports/Component/StaticMesh/FStaticMeshComponentLODInfo.cs#L75-L85) reads only MapBuildDataId here. OriginalMapBuildDataId is a 5.5+ branch. Use the registry and GUID together as in `X/LightmapProbe.cs:36–46`.

**Collision.** [UBodySetup](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Objects/PhysicsEngine/UBodySetup.cs) exposes DefaultInstance, CookedFormatData and typed AggGeom. [FKAggregateGeom](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Objects/PhysicsEngine/FKAggregateGeom.cs) includes tapered capsules alongside the convex, box, sphere and capsule arrays used in `X/CollisionBuilder.cs:513–534`. Keep analytic shapes and local transforms before any tessellation. Empty typed arrays can come from defaults. Preserve trace mode including UseDefault, component BodyInstance tags and opaque cooked formats when query behaviour is unresolved.

**Transform and instance details.** `GetRelativeTransform()` follows templates for scale but stops at the first location or rotation and supplies defaults for the other. For partial overrides inspect location, rotation and scale independently along the template chain. Respect explicit zero and identity. Guard against cycles and distinguish missing data from known defaults. `GetInstances()` returns the first nonempty instance array through Template. Confirm the origin and custom data together before using that fallback. Compose instance, component, ancestors and streamed-level transforms once.

In stock UE 5.3.2 `Engine/Private/InstancedStaticMesh.cpp:2828–2856`, the source index selects both custom floats starting at `index * NumCustomDataFloats` and `PerInstanceLightmapData[index].LightmapUVBias/ShadowmapUVBias`. The render index selects the destination. `HierarchicalInstancedStaticMesh.cpp:694,3246` uses SortedInstances from render to source and the inverse reorder table from source to render. Check ranges, filtered instances and count compatibility. Do not apply the reorder twice. The per-instance biases substitute for the corresponding bias in the vertex path. Keep the shared scale. Check LOD sharing before assuming a distinct GUID at every LOD.

`../val-viz-lab/local-assets/19r8-stonebrick-native-eligibility/cooked.json` has five transforms, zero custom floats and one LOD record. It cannot establish how a nonempty foliage custom stream behaves. The [atlas census](legacy-knowledge-recovery.md#registry-joins-lightmap-coordinates-and-atlas-data) excluded instanced and foliage cases. Use the engine rule on conforming records and inspect a populated example during extraction if encountered. For a LOD with UVs, UE clamps an out-of-range lightmap coordinate index to the available range (`RT/Engine/Private/Rendering/StaticMeshVertexBuffer.cpp:615–619` and `RT/Engine/Private/Components/StaticMeshComponent.cpp:1645–1652` in the [source key](legacy-knowledge-recovery.md)). This does not supply an absent mesh property. Resolve its default before clamping.

### Shader resource access

Call `Session::shader_catalog` independently of scene reads. The pinned pipeline reader checks the descriptor sizes. The bridge checks disjoint spans and the native reader compares the named stages to the TOC hashes. Original cache bytes retain state beyond the stage and cull projection. The native archive reader uses bounded spans over the seven v1 tables so counts can be validated before allocation. Each map's first/count range indexes the shared indices table. `read_group` requests only the selected chunk, preferring its owning container. `ShaderPayload::member` returns a checked view into that payload. Keep the payload alive while using the view. `read_wrapper` reports DXBC and DXIL bitcode spans relative to the member. No instruction interpretation takes place.

13.11 returned 28 archives, 43,612 map rows, 352,758 output rows and 54,963 groups including copies across archives. There were 38,062 nonempty package views and 667 PSOs. All 1,848 Ascent material resource slots matched platform and resource hash. Integration checks verify the 19 ordered members and 30 occupied frozen rows per StoneBrickWall SM6 quality, the two documented D3D12 wrapper spans, short input rejection and the two culling variants. Shader types and resource indices use the pinned typed projection. VF context comes from the owning mesh map. The original image, name and vtable patches, pointer tables and layout dependencies remain available for independent validation of indexed pointers. Wide wrapper names, non-v25 PSOs and other writer profiles remain unsupported.

### Conventional collision

Each unique mesh carries its BodySetup identity, trace and response settings, optional defaults, explicit complex mesh link, collision LOD and local aggregate geometry. Apply the convex element transform or primitive center and rotation before the placement transform. UE capsule segment length excludes both hemispheres. Standalone component box extents and capsule half heights have different units from aggregate shape dimensions. Component profile data and mesh defaults remain separate. These observations cannot establish gameplay blocking.

Ascent produced 1,237 bodies, 55 boxes, two capsules and 544 convex hulls with 12,327 vertices. There were 1,225 opaque cooked format entries. The format, flags, byte count and offset are available. One Foxtrot cable and two Plummet meshes retained empty convex elements (no vertices or indices). These are reported individually and do not invalidate the visual LODs. Physics engine acceleration structures are not decoded. Visual section collision flags and collision LOD references remain independent of these blobs.

### Level lighting

The scene batch follows the level's MapBuildData property. Look up each component LOD build ID in that level's `builds` table. Keep instance bias arrays in serialized order, separate from source instance transforms and reorder tables. The two lightmap texture slots are HQ and LQ. Sky occlusion, AO, virtual textures, embedded shadow and separate shadow links remain independent. No lighting scenario selection or runtime visibility is assumed.

`Level::environment` uses package-local export indices matching actors and components. Fields are local serialized values, including nested Settings entries, without synthesized defaults. Missing fields have no row. Unsupported representations carry a type string. Ascent returned 41 registries, 5,037 mesh build rows, 5,036 matching component LODs and 151 environment objects. Art A matched 206 LOD0 GUIDs in 231 entries, including atlas 14. Other registry tables such as volumetric lighting remain outside this projection.

### Ordinary texture decoding

[UTexture.cs:193–211](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports/Texture/UTexture.cs#L193-L211) indexes the serialized array and returns null on a failed exact request. `GetFirstMipIndex` searches for valid bulk and can return −1. `GetMipBySize` can silently fall back to the first valid mip. Keep array index, FirstMipToSerialize and dimensions independently. [FByteBulkData.TryCreateReader](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Objects/FByteBulkData.cs#L66-L75) can substitute an empty array for null data. Validate the byte count for each requested surface before decoding.

**Texture scope.** [Conversion's TextureDecoder](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse-Conversion/Textures/TextureDecoder.cs) includes Decode and DecodeMip paths for DXT1/3/5, BC4/5/6H/7, BGRA8, G8 and FloatRGBA among others. Core provides cooked data access independently. The strongest target controls are BC4 AO, DXT5 HQ and FloatRGBA sky references. Preserve linear data, alpha and HDR precision. Choose one decoding path during extraction after checking channel ordering, normal reconstruction and mip behaviour. A decoder supporting a format does not guarantee the desired output precision. Preserve VT metadata when encountered, defer tiled reconstruction until needed.

**First candidate for native workers.** [bcdec.h](https://github.com/iOrange/bcdec/blob/main/bcdec.h#L90-L106) exposes block functions for BC1–7. Use BC4 as R, BC5 as RG and BC3 as straight RGBA. This avoids baking normal reconstruction into the source channels. For a BC3 surface check `ceil(w/4) × ceil(h/4) × 16` bytes with bounded arithmetic, decode into an aligned 4×4 scratch block and clip edge writes. BC4 uses eight bytes per block. Handle G8, BGRA8 and four little-endian binary16 components for FloatRGBA directly. Conversion's DecodeBytes maps BC6H to RGBA8, so prefer a float or half path for HDR. Before pinning, compare BC4 AO and DXT5 HQ against [retained atlases](legacy-knowledge-recovery.md#registry-joins-lightmap-coordinates-and-atlas-data), including alpha, a sub-block mip, a two-channel normal and a sky value over one. Check interpolation differences explicitly. No decoder benchmark or parity run is claimed.

**Production texture path.** AssetRipper.TextureDecoder 2.6.2 is MIT licensed, has no transitive .NET 10 dependencies and adds a 172 KiB managed assembly. Its span overloads decode directly to native storage after releasing the provider lock. This avoids introducing a native third-party source dependency. BC4 and BC5 return R and RG. DXT1/3/5 and BC7 return RGBA. Native G8, BGRA8, RGBA8 and FloatRGBA handling preserves bytes except for BGRA swizzling. Half floats remain little-endian binary16. BC6H uses unsigned RGB binary16 as specified by D3D12RHI.cpp for PF_BC6H. Virtual tile reconstruction remains unavailable. The cohort check decodes one top mip per encountered material-linked format and class, including a four-slice DXT1 array. Two render targets have no ordinary mip payload.

The 13.11 integration test checks top and final mips of Ascent Art A AO and HQ atlas 14, BasaltC DF/NM/MRA and AscentSkyMixSmall_CubeMap. The first five use external bulk flags 66817 and inline tails 72. The cube has six contiguous faces, depth one and inline data. Tests compare decoded pixel regression values, payload lengths and exact half bytes across faces. Pixel regressions alone do not establish independent interpolation parity.

### Material and shader inputs to preserve

**Production material reads.** `Session::read_material` returns one declaring export. The shared map run follows parents from mesh slots and component overrides, detects cycles, and reads unique hard-linked texture metadata. Soft cached defaults remain soft paths. The provider stays serialized. One in-memory batch per material carries original parameter rows, cache and remap arrays, frozen bytes, grouped expressions, buffer members and preshader ranges. Optional arrays distinguish absent and empty tables. Association −1 marks unavailable identity. The reader does not evaluate programs or select permutations.

Ascent returned 771 distinct material exports, 6,044 combined parameter and default rows, 1,848 resource slots and 1,090 hard-linked textures with 10,508 mips before lighting. BasaltB and SmRocks share Low SM6 resource 47B1DB399A2B6E11EA23583CC60317689B117B86 with distinct map IDs. The integration test checks both Diffuse expressions at texture index one, different direct overrides, the base reference table and StoneBrickWall's first resource. The patch surfaces failures caught while reading inline resources on both materials and instances. Nonstandard uniform layouts remain unverified.

`Material::defaults` pairs each runtime entry with the parallel value
array by UE 5.3 `EMaterialParameterType` and serialized ordinal. See
`MaterialTypes.h` and `MaterialCachedData.cpp`. The projection preserves
primitive data indices, font pages and dynamic switch flags when present.
An unpaired array produces a diagnostic. Layer and blend links in
`Material::properties` retain array order. A parent remap is separate
from the local stack and from the override rows in `Material::parameters`.

Use [Material classes at the pin](https://github.com/FabianFG/CUE4Parse/tree/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports/Material). Retain a level for each object in the chain, linked by source identities. A name-keyed `GetParams` result cannot preserve all these distinctions.

| Category | Stock access | Raw inspection or limitations |
| --- | --- | --- |
| Instance inputs | `UMaterialInstance.Parent/bHasStaticPermutationResource/BasePropertyOverrides` and `UMaterialInstanceConstant.ScalarParameterValues/VectorParameterValues/TextureParameterValues` | Keep kind, FName spelling and number, association, signed index, expression GUID, typed value including alpha, explicit null and object class/path. Preserve legacy parameter names when present. For other kinds inspect the relevant arrays, including font page, double vector, runtime VT and sparse volume overrides where present. Dynamic instances do not inherit the constant class's typed arrays. |
| Static and base properties | `UMaterialInstance.StaticParameters` reads StaticParameters or StaticParametersRuntime. `FStaticParameterSet` exposes StaticSwitchParameters, StaticComponentMaskParameters and MaterialLayersParameters. | Keep bOverride separately from value, RGBA masks, base blend, cutoff, two-sided, shading and dither fields. Inspect raw override flags where the typed struct lacks one, notably shading model. Keep root material defaults distinct. `FStaticMaterialLayersParameter.Value` exposes only a deprecated KeyString in this reader's binary FMaterialLayersFunctions. Look for actual Layers/Blends references in fallback data before concluding a stack is known. |
| Layer mapping | `UMaterialInstance.CachedData` is a fallback struct. | Read ParentLayerIndexRemap as a signed integer array. Preserve missing, empty, invalid and −1 entries. Apply remapping later in material. The Split Graffiti example only established property presence. |
| Cached expressions | `UMaterialInterface.CachedExpressionData` is a fallback struct. | Preserve ordered ReferencedTextures object slots including repeats and nulls. Read RuntimeEntries by tag ArrayIndex, pair ParameterInfoSet with the corresponding typed values. In this profile 3/5/6 map to TextureValues, RuntimeVirtualTextureValues and SparseVolumeTextureValues. Keep soft paths and resolved references. Check counts. Inspect other kinds only when needed. |
| Resource ownership | `UMaterialInterface.LoadedMaterialResources[i].LoadedShaderMap`, `FMaterialShaderMap.ShaderMapId`, ShaderPlatform, ResourceHash and optional Code | Record declaring export, resource index, feature, quality, CookedShaderMapIdHash, ordered inline shader hashes/code if present and archive references otherwise. Keep the querying child separately. A static flag, empty list and decode failure are different observations. |
| Uniform expressions | `Content.MaterialCompilationOutput.UniformExpressionSet` in [MaterialResourceTypes.cs](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports/Material/MaterialResourceTypes.cs) | Preserve UniformNumericParameters with ParameterType, full ParameterInfo and DefaultValueOffset, the DefaultValues bytes, UniformTextureParameters by group and occurrence with TextureIndex, SamplerSource and VirtualTextureLayerIndex. Include ParameterCollections, VTStacks and external texture records when present. |
| Buffer and programs | `FUniformExpressionSet.UniformBufferLayoutInitializer`, UniformPreshaderBufferSize, UniformPreshaders, UniformPreshaderFields and UniformPreshaderData | Keep initializer name, hash, constant size, slots/flags, ordered resource offsets and member types. Keep opcode ranges, field ranges, result types, component indices and buffer offsets in original units. Preserve Data bytes, Names, NamesOffset, StructTypes, StructComponentTypes and format flags when present. Decoding the header is distinct from executing the program. |
| Frozen membership | `FShaderMapContent.ShaderTypes/ShaderPermutations/Shaders/ShaderPipelines`, `FMaterialShaderMapContent.OrderedMeshShaderMaps`, `FShaderPipeline.TypeName/Shaders/PermutationIds` | Preserve mesh VF, pipeline context and nullable stage slots. `FShader` supplies Type, VFType, Target, ResourceIndex, SortKey, Bindings, ParameterMapInfo, UniformBufferParameterStructs and UniformBufferParameters. Keep these associations in order. A typed default hash may hide an indexed null. |
| Frozen bytes | `FMemoryImageResult` on `map.FrozenArchive` and `FShaderMapPointerTable` on `map.PointerTable` | Retain FrozenObject bytes even though marked JsonIgnore, LayoutParameters, name patches (ScriptNames and MinimalNames), VTables, Types, VFTypes and TypeDependencies including saved size/hash. Keep these tables local to the image. Use the [bounded native interpretation](legacy-knowledge-recovery.md#frozen-shader-maps) where the typed projection loses identity. |

`UMaterial` and `UMaterialInstance` can catch a failed inline shader-map read after appending a prefix. Surface the diagnostic alongside any partial resources. The reference `MaterialUniformProbe.cs::InlineDecodeErrors` illustrates this trap. `RawMaterialParameters.cs::ReadDirectRows` and `CookedTextureEvidence.cs::ReadCachedDefaults/ReadCachedReferences/ReadParentLayerRemap` show which properties needed direct inspection. Those probes omitted some values or imposed reporting limits. Neither omission is a cooked format limit.

### Where additional binary work is justified

| Source | Stock capability | Remaining work in asset |
| --- | --- | --- |
| [FFilePackageStoreEntry](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/IO/Objects/FFilePackageStoreEntry.cs) | Reads ImportedPackages but skips the eight-byte ShaderMapHashes view in NoExportInfo. | Read the ContainerHeader chunk via `IoStoreReader.TocResource.ChunkIds` and `Read(FIoChunkId)`. Decode just the self-relative view described in [package store v3](legacy-knowledge-recovery.md#package-store-and-archive-v1). Keep package associations separate from resource ownership. |
| [FShaderCodeArchive](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Shaders/FShaderCodeArchive.cs) | Consumes the version and exposes SerializedShaders as [FIoStoreShaderCodeArchive](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Shaders/FIoStoreShaderCodeArchive.cs) for UE5 v1. It does **not** populate ShaderCode for these external groups. | Prefer the existing arrays ShaderMapHashes, ShaderHashes, ShaderGroupIoHashes, ShaderMapEntries, ShaderEntries, ShaderGroupEntries and ShaderIndices. Preserve their order. The old separate binary table reader is optional. Check packed offsets against group bounds. |
| Group payload | `IoStoreReader.DoesChunkExist/TryResolve/Read` can address the group by chunk ID. | Resolve across containers, distinguish outer block decoding from inner group compression, decode once and slice by same-group offsets. Preserve the complete wrapped member, its stage, output hash, map ordinal, origin and bounded inner DXBC view. |
| D3D12 wrapper | Core supplies the member through the archive and chunk operations above. | Decode [resource table, names and optional records](legacy-knowledge-recovery.md#d3d12-wrapper-before-disassembly) in asset. Bound the code by the optional trailer and validate the inner container range. A magic scan like the legacy FindDxbc cannot recover bindings. See `RT/RenderCore/Public/ShaderCore.h:423–432,877–897`. |
| Pipeline cache | [FPipelineCacheFile](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Shaders/PSOPipelineCache/FPipelineCacheFile.cs#L18-L38) exposes Header, TOC and PSOs directly, though its JSON converter omits PSOs. | Use the typed v25 reader first. Retain original cache spans if unreduced state is needed. See checks below. |

**Group identity and slicing.** Preserve all 12 bytes from the archive. [FIoChunkId](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/IO/Objects/FIoChunkId.cs#L116-L134) compares only ChunkId and ChunkType, hashes all bytes and prints only two fields. [IoStoreReader.TryResolve](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/IO/IoStoreReader.cs#L167-L241) can accept a hash match. Verify the exact TOC ID and corresponding offset/length against the resolved range before reading, including on cross-container fallback. Keep origins for duplicate IDs. Do not round-trip the stored index through a constructor that swaps its bytes.

The packed entry uses a signed long in core. Mask its shifted UncompressedOffsetInGroup with `0x3fffffff` to match the unsigned 30-bit UE field (`RT/RenderCore/Public/ShaderCodeArchive.h:436–443`). Use [retoc's group traversal](https://github.com/trumank/retoc/blob/master/retoc/src/shader_library.rs#L230-L279) as a reference for sorting all group offsets. Schedule selected work by group as in `X/ShaderMapProbe.Extraction.cs:40–99`, keeping map ordinals intact. Reading only selected offsets can merge an unselected neighbour into the member. Reuse [Compression.Decompress](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/Compression/Compression.cs#L81-L109) on spans for the inner Oodle step. It checks exact output length. No Rust dependency or separate native Oodle binding is needed.

**Frozen identity.** `MaterialResourceTypes.cs:222–229` shifts each type word right by one before table lookup. Null and slot zero can then coincide. Apply `X/FrozenMaterialShaderMembership.cs::IndexedSlot` to original words only where the typed result is insufficient, checking indices, stage, resource ordinal and sort key against the typed rows. Keep the full [profile checks](legacy-knowledge-recovery.md#frozen-shader-maps) for this version.

**PSO verification (source comparison only).** Compare [TOC](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Shaders/PSOPipelineCache/FPipelineCacheFileFormatTOC.cs#L20-L102) and [descriptors](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Shaders/PSOPipelineCache/FPipelineCacheFileFormatPSO.cs#L97-L180) with `RT/RHI/Private/PipelineFileCache.cpp:81–88,1193–1335`. The v25 branches include mesh and amplification hashes, depth clip, line AA and fragment density. The reader verifies both TOC guards and per-descriptor consumed size. Check version, game, platform, disjoint in-file ranges, nonzero stage hashes against TOC sets and [the retained 664 graphics and three compute control](legacy-knowledge-recovery.md#pipeline-state-cache). Preserve vertex declarations and named stages. ReduceRTFlags masks flags to SRGB and Shared, and two bytes per target are skipped. Slice original records via FileOffset/FileSize if needed. A bad descriptor can abort the constructor. Isolate that cache failure from scene extraction. For per-entry recovery reuse the public header, TOC and descriptor constructors on checked ranges. Ray tracing is outside this control and its branch constructs an empty descriptor without consuming the body.

**Other potential reader losses.** `FStaticMeshUVItem.SerializeTangents` converts the high-precision path to FPackedNormal, `FInstancedStaticMeshInstanceData` keeps the original matrix private and exposes TransformData, and `UInstancedStaticMeshComponent.Deserialize` skips cooked render data in the applicable version branches. A public projection may therefore lose original precision, shear or render-only fields. Check the actual target payload and accessible raw range first. A small upstream exposure or reader fix is justified if a required field is discarded before it can be observed, or deserialization fails before the object is available. A field absent from the cook cannot be recovered by patching CUE4Parse.

### Dependency and platform checks

The source review on 2026-12-18 used the pinned core, local UE 5.3.2 and Val-Viz-Lab revisions in the [source key](legacy-knowledge-recovery.md#source-locations-and-conventions). Only Linux is in scope for initial builds and tests.

| Dependency | Evidence and implementation choice |
| --- | --- |
| .NET hosting | Use the target SDK's [hostfxr.h](https://github.com/dotnet/runtime/blob/v10.0.0/src/native/corehost/hostfxr.h#L12-L23) and [coreclr_delegates.h](https://github.com/dotnet/runtime/blob/v10.0.0/src/native/corehost/coreclr_delegates.h#L12-L33) typedefs. Windows has wide char_t and distinct calling convention macros. Convert host paths separately from bridge UTF-8. Resolve the matching host pack and dynamic library for the process OS and architecture. Keep platform loading private. |
| Native extension | The cached core NuGet package contains only a Windows x86-64 PE `lib/net10.0/CUE4Parse-Natives.dll` alongside core. [Feature detection](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/Utils/CUE4Parse-Natives.cs#L16-L46) tolerates a missing library. Avoid making a feature requiring this binary mandatory. A Windows cook does not require a Windows host. |
| Compression | [OodleHelper](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/Compression/OodleHelper.cs#L23-L63) and [ZlibHelper](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/Compression/ZlibHelper.cs#L20-L50) choose Windows defaults off Linux and can download. For offline use validate the configured local binaries and pass constructed codec instances to Initialize. Reuse compatible process-wide instances across reopen, reject conflicting configurations while in use. Do not hard-code the reference x64 paths. |
| Portable fallback | [Compression.cs:24–50](https://github.com/FabianFG/CUE4Parse/blob/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/Compression/Compression.cs#L24-L50) registers OodleSharp by default and supports native replacement. The pin depends on OodleSharp 0.0.1. This does not establish target compatibility or Apple Silicon support. Compare managed and known native results for a mapping if compressed, a mounted block and an inner shader group in separate processes before relaxing the local codec requirement. A matching local library or verified fallback is necessary on each future host. |
| Native processing | Keep BC decoding CPU-only and isolate its header in one translation unit. Avoid unaligned typed reads of cooked spans, OS-sized integers and compiler bitfield layouts. Keep FTXUI in the application and oneTBB private to parallel work. Neither is needed for a serial asset caller. |

### Boundary to implement first

Open a mounted session, enumerate or request a bounded selection, return typed native-owned records with indices into contiguous arrays, and retrieve identified bulk slices as needed. Group related properties in the same read. Preserve original IDs, ordering, units and availability where a missing value changes interpretation. Return only the selected source data, including raw shader/frozen blocks needed downstream. Keep the managed provider alive for deferred reads and serialize calls into it. Native work on detached buffers can continue independently. Shader instructions, preshader evaluation, effective instance values and export decisions belong to later milestones.

See the [milestone review](#milestone-1-review) for verified behaviour
on the Linux cook and the remaining limits of this extraction scope.
