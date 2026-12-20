# Milestones 1 and 2 engineering review

## Decision

**Milestone 1 — recommend sign-off** for conventional scene and asset extraction on the reviewed cook. Every world was reached and every primary map completed extraction without a failed item. Warnings remain visible. Gameplay collision fidelity, skeletal pose evaluation, Nanite reconstruction and general virtual texture assembly remain outside this result.

**Milestone 2 — recommend sign-off** for static shader dependencies with explicit per-effect limitations. The audit reproduced Phase 2D.2C. All observed vertex and pixel output components, explicit discards and emitted geometry components have complete dependencies. Compute has 2,250 unresolved external effects. A consumer requiring dispatch results would be blocked by those gaps.

**Milestone 3 remains on hold for user approval.** No engineering blocker was found for the planned material work on the reviewed VS/PS paths. No material resolution, packaging or automatic output writing was added.

## Baseline and findings

Started on `main` at `6ca49bc5e667920bc07059976a891c88e7013379`. Only the untracked task brief `review.md` was present. The mounted Valorant WindowsClient snapshot matched the 13.11.00.6022148 controls. Linux x86-64, Ryzen 7 5800X3D (8 cores, 16 threads), 62 GiB usable RAM, Clang and LLVM 23.1.7, CMake 4.5.1, Ninja, .NET SDK 10.0.116. Timings use the integrated `clang-release` preset.

| Severity | Evidence and disposition | Commit |
| --- | --- | --- |
| High for malformed input | The tracer compared array elements individually with a byte limit. Two globals of 8,191 i32s and two floats passed at 32,772 bytes. Charge supported TGSM allocations against one 32,768-byte budget using the module layout, dividing before multiplication. Test the exact boundary and overflow. | `b74b5e0` |
| Medium | Maps required opt-in analysis and scope policy differed by caller. Centralize resolution, reject incompatible combinations and stream primary maps through one session. A missing world followed by Init checks recovery on the same mount. | `9309fc4`, `39a7847` |
| Medium | Discovery left setup to the operator. Compute could show zero affected programs despite partial effects. Correct reporting, stage attribution and duplicate diagnostics, add focused setup and independent batch pages. | `618501d` |
| Medium | A long compute description squeezed the profile and hash to unreadable fragments in a 155-column terminal. Shrink the context first and exercise a 300-character record. | `38a1798`, `93eaca0` |
| Low | Widget implementation and the split shader import interface leaked across targets. Isolate them, propagate C++23 and compile declared header sets with their consumer requirements. | `208bb94` |

Keep `unweave-extract` because the existing target, examples and callers already use it. A rename would break paths or require a second entry point without changing functionality. Remove `--shaders`, use `--until extract` for the former map default or `--until shader` to require analysis. The [setup guide](setup.md#integrated-shader-analysis) covers CLI and mounted-session migration. Standalone `unweave-shader` stays independent.

## Worlds and extraction

Discovery returned 28 containers, 293,241 packages and 925 game map packages. Scanning all container inventories added Engine Entry and LiveStory, giving 927 distinct world paths. There were 44 repeated case-insensitive file names in the game map list, including Range sublevels. Use exact package paths. Selection deduplicates paths only. Series of streamed occurrences retain their own placement context.

The 13.11 selection rule under `/Game/Maps/` matches the stem against its parent ignoring ASCII case, excluding AuxiliaryZones. It also admits the five Duel Skirmish roots, Poveglia/Range, PovegliaV2/RangeV2, Menu/MainMenuV2 and PregameV2/CharacterSelectPersistentLevel. This gives **30 primary, 894 sublevel and 3 auxiliary** worlds. LiveStory is streamed. The cohort also visits Entry and Duality_Mode_Alt4 separately. This naming rule needs review when the cook changes.

### Primary map results

Each row is a fresh Automatic process with eight participants, including referenced levels. Levels count occurrences, meshes count distinct requested geometry paths, placements follow `placement_count()`, materials include parents and textures count distinct linked metadata reads. Programs count unique SM6 executables within the map. Warnings count diagnostics, including multiple LODs. Seconds include process startup and shutdown. Peak MiB is Linux child `ru_maxrss` for that process, including the provider, runtime and native allocations. It cannot be summed or used as incremental map memory.

| Map | Levels | Meshes | Placements | Materials | Textures | Programs | Warnings | Errors | Seconds | Peak MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| AbilityDraft | 69 | 1095 | 6514 | 780 | 1320 | 3773 | 30 | 0 | 5.242 | 1089 |
| Ascent | 44 | 1237 | 9983 | 771 | 1090 | 2818 | 205 | 0 | 4.925 | 1062 |
| Bonsai | 51 | 1256 | 10998 | 795 | 1077 | 2256 | 54 | 0 | 4.783 | 1024 |
| Canyon | 35 | 748 | 8270 | 610 | 767 | 3132 | 26 | 0 | 4.778 | 1105 |
| Duality | 45 | 1003 | 10608 | 710 | 956 | 1962 | 40 | 0 | 4.212 | 973 |
| Skirmish_A | 13 | 160 | 941 | 148 | 305 | 1328 | 18 | 0 | 2.083 | 795 |
| Skirmish_B | 13 | 160 | 951 | 147 | 301 | 1328 | 18 | 0 | 2.244 | 793 |
| Skirmish_C | 13 | 160 | 996 | 149 | 304 | 1328 | 18 | 0 | 2.213 | 790 |
| Skirmish_E | 13 | 162 | 962 | 152 | 311 | 1328 | 18 | 0 | 2.335 | 831 |
| Skirmish_D | 13 | 162 | 951 | 152 | 311 | 1328 | 18 | 0 | 2.268 | 830 |
| Foxtrot | 38 | 909 | 8863 | 701 | 1189 | 2965 | 40 | 0 | 4.482 | 1021 |
| HURM_Alley | 20 | 770 | 4472 | 632 | 919 | 2545 | 27 | 0 | 3.873 | 996 |
| HURM_Bowl | 22 | 816 | 5133 | 671 | 1065 | 2489 | 48 | 0 | 4.031 | 1018 |
| HURM_Helix | 23 | 966 | 5797 | 882 | 1286 | 3090 | 36 | 0 | 4.51 | 1050 |
| HURM_HighTide | 22 | 1119 | 5475 | 1089 | 1306 | 4565 | 24 | 0 | 5.252 | 1075 |
| HURM_Yard | 18 | 630 | 3709 | 528 | 865 | 2079 | 70 | 0 | 3.228 | 982 |
| Infinity | 42 | 1206 | 10369 | 636 | 711 | 3315 | 9 | 0 | 4.911 | 1064 |
| Init | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1.067 | 590 |
| Jam | 40 | 755 | 7445 | 553 | 524 | 2421 | 8 | 0 | 3.958 | 991 |
| Juliett | 42 | 1368 | 9261 | 952 | 1150 | 3340 | 39 | 0 | 5.156 | 1095 |
| MainMenuV2 | 1 | 4 | 5 | 11 | 17 | 334 | 1 | 0 | 1.393 | 688 |
| NPEV2 | 66 | 1569 | 17764 | 911 | 1280 | 3574 | 52 | 0 | 5.668 | 1190 |
| Pitt | 41 | 1180 | 10625 | 811 | 1205 | 2800 | 51 | 0 | 4.992 | 1094 |
| Plummet | 37 | 1375 | 10049 | 770 | 928 | 4087 | 9 | 0 | 6.015 | 1144 |
| Port | 37 | 853 | 9813 | 707 | 919 | 3148 | 28 | 0 | 4.993 | 1173 |
| Range | 45 | 1114 | 10066 | 583 | 880 | 3464 | 63 | 0 | 4.893 | 1079 |
| RangeV2 | 46 | 964 | 7255 | 584 | 815 | 3178 | 43 | 0 | 4.439 | 1005 |
| CharacterSelectPersistentLevel | 3 | 24 | 297 | 34 | 68 | 603 | 3 | 0 | 1.613 | 719 |
| Rook | 55 | 1215 | 9633 | 1200 | 877 | 3500 | 21 | 0 | 5.196 | 1099 |
| Triad | 52 | 901 | 10725 | 582 | 777 | 2205 | 23 | 0 | 4.384 | 1637 |
| **Sum of rows** | **960** | **23881** | **197930** | **17251** | **23523** | **74283** | **1040** | **0** | — | — |

Init had no matching geometry and completed. The other 29 were partial. All warnings reconcile to 1,026 cooked-out LOD1 and three LOD2 records, six attachments requiring a skeletal pose (Menu 1, NPEV2 3, Range and RangeV2 1 each), three empty convex elements and two render targets without an ordinary mip. Preserve the missing information. Substituting geometry, transforms or pixels would misrepresent the cook.

Compared individual CLI results with `--all-maps` after excluding timings and allocation counters. All counts and the warning multiset matched. Extraction-only counts agreed as well. A separate native consumer compared the ordered level paths, component paths, mesh targets and placement multiplicities, sorted asset keys, archive paths, shader indices, output hashes, program indices, frozen map memberships and PSO links for each batch callback with a fresh run. All 30 matched. This checks identity and isolation without comparing every decoded vertex byte.

### Traversal and asset controls

- Two passes of `asset_cohort` reached 927/927 each. Including auxiliary roots there were 962 level occurrences, 930 streaming links, 147,323 actors, 194,294 components, 26,641 attachment links and 197,937 placements per pass. Infinity has 41 unique levels across 42 occurrences, NPEV2 53 across 66. Collapsing repeated paths would lose placements. RSS after releasing each pass was 1,435 and 1,438 MiB with the session open. This is a bounded observation over two passes.
- The cohort counted 21,684 inherited meshes, 15,682 override arrays and 34,057 cluster nodes. Checks included relative and absolute placement transforms, attachment chains, instance hierarchy, section ranges, UV sets, paints, null assignments, LOD availability and collision bodies. NPEV2 exercised 32-bit indices. Ascent had 593 compatible painted cases, 55 boxes, two capsules and 544 convex objects. Opaque physics payloads are retained.
- Ascent had 41 registries, 5,037 build records and 5,036 linked mesh LODs. Build records and links have different cardinalities. The Art A control checks 206 links, lightmap scale, bias and textures. Texture checks include mip bounds and decoded samples, arrays and cubes. Metadata traversal does not decode every surface.
- BasaltB checks physical origin across containers. The cohort counted 61,661 defaults, 222 layer stacks, 15,245 remaps and 46,744 matched resources. Ascent's instanced wall resolves its section override to StoneBrickWall. The tests exercise ordered archive members, group decoding, wrapper bounds, bad inputs and native lifetime across session closure.

## Shader reconciliation

Ran `--audit-sm6` independently of maps. Counts agree with the [Phase 2D.2C reference](../research/dxil-coverage.md#phase-2d2c-results). Entries are archive rows. A program is an executable keyed by stage, model, version and exact bitcode. Effects are static instruction sites. Visits can vary by invocation and loop iteration.

| Profile | Entries | Verified programs | Observable results |
| --- | ---: | ---: | --- |
| VS 6.6 | 39,895 | 36,900 | 975,442 complete components |
| PS 6.6 | 136,734 | 124,931 | 508,645 complete components and one complete UAV store |
| GS 6.6 | 4 | 4 | 27 emits, 8 cuts and 243 complete emitted snapshots of components |
| CS 6.6 | 987 | 987 | 4,239 stores and 295 atomic updates |
| **Total** | **177,620** | **162,822** | **All parsed, verified and decoded** |

All entries had STAT. No malformed programs, unsupported programs, entry errors or entry diagnostics. The 161,831 VS/PS programs yielded 1,484,087 complete components and 25,792 complete explicit discard sites. Among components, 1,357,250 need runtime inputs and 1,088,786 have validity conditions, including 136,341 bounds and 1,020 termination requirements. These sets overlap. Inspecting the 17 VS/PS graphs without output components found 13 discard sites and one store. The outputless clear explains the dashboard's **4,240** stores across stages. An empty signature cannot imply a kill or prove that an invocation has no effects.

For compute, 2,197 stores and 87 atomic updates are complete. The other 2,042 stores and 208 atomic updates are partial. This gives 2,284 complete and **2,250 partial** out of 4,534, with 844 complete programs, 94 mixed and 49 entirely partial. Every effect requires runtime inputs and 4,243 have validity conditions. The 5,319 reported issues are unresolved source sites. Count each affected external effect once, even when several issues reach its slice.

| Source of uncertainty | Sites | Programs | Affected effects, overlapping |
| --- | ---: | ---: | ---: |
| UAV read | 112 | 24 | 660 |
| Resource atomic previous value | 233 | 27 | 1,817 |
| Shared atomic previous value | 5 | 5 | 228 |
| Shared load visibility | 4,969 | 110 | 962 |

### Independent checks and limits

- Walked retained graphs through the public API. Counting atomic update nodes and the separate old-value references gives 295 updates, 233 referenced results and **62 unused results**. All updates survive. For each store and atomic root, a separate traversal of ordered operands and execution guards that stopped at candidate-writer lists still reached a resource previous value for 1,802 effects. The other 15 reach it only through possible writers. They remain partial. Different views can alias, other invocations may execute the same site, and neither a unique static update nor a fence fixes the preceding value. A useful next proof would require bound, non-overlapping resource ranges and per-visit address and ordering facts. Removing candidates by handle alone is unsound.
- The two unfenced controls `09A527DF` and `4C392669` each have three complete loads and respectively four and five complete resource writes. A flattened thread index, disjoint records, closed object uses and one dominating noncyclic store justify each link. In contrast, `i & 31` aliases threads 0 and 32, a bypass can skip the writer, and two stores fail the unique-writer test. Added regressions keep a separate write complete. The last case could admit a last-dominating-store proof under stricter non-interference assumptions. It offers no demonstrated cook gain.
- The XOR neighbour in `7F36020B` has no guaranteed visibility. Four other unfenced programs use stride 16 with data-dependent offsets. Whole-object bounds do not establish record bounds. Of 4,975 shared loads only the six above were proved. The graph records 4,811 shared stores, 45 shared atomics, 2,575 wave calls and 824 barriers. A fence orders memory. Group rendezvous additionally requires converged participation. Neither establishes which invocation wrote the value. Wave lane selection depends on an active source lane.
- Checked authored IR and real DXIL against explicit dataflow. A structured stride of 16, element 2 and offset 4 gives byte 36. Mask 1 omits lane 1. A three-visit recurrence feeds the next value back through the false edge. Nested exits and bypass paths keep distinct predecessor values, including unwritten lanes. Geometry emission invalidates register state only on the emitting path. Discard guards constrain subsequent writes. Tests also cover private array definitions, dynamic writes, zero-body paths, precision flags, signed zero, projection order and unsupported inputs. Graph equality across runs is an additional determinism check.
- In SmRocks, two SampleBias occurrences retain independent handles. The alpha dependency of the cube comes from A lane 3. Swapping samples or reversing the colour difference changes the tested flow. Legacy buffer row 9, lane 3 gives byte 156. Matching signatures and use edges allow stage linking without decoding again. The audit saw 162,807 legacy layouts and 15 native. Although 162,817 programs use i8 arguments, the storage scan found zero i8 storage cases. Keep the narrow LLVM import override and the original layout. Recheck any future i8 storage before using imported pointer offsets.
- Retained inspection verified each entry's wrapper, STAT reflection, diagnostics and shared program reference. Only byte-identical containers reuse inspection (6,181 reuses). Ascent has 50,913 memberships, 4,972 entries, 2,818 programs, 74,936 frozen slots including 3,056 pipeline slots, and 1,204 PSO stage links. Tests check owner, ordinal, frequency, hash, distinct wrappers sharing computations and graph equality at one and eight participants. Both local and instanced factory controls preserve 61 fixed-loop vertex variants each.

Milestone 3 should request retention, use the declaring resource, parent chain, remaps, wrapper bindings, frozen slots and stage signatures, then follow reads, operand indices, uses and guards. Bind preshader fields by byte and lane. Keep substitutions in per-use state keyed by placement, selected entry, consumer edge and invocation or loop visit as applicable. Shared graphs stay immutable. Summary mode deliberately releases computations. This review establishes the information available for binding. It makes no claim of resolved materials, GPU numerical parity or final dispatch contents.

## Dashboard acceptance

Used the real Release executable in a Linux PTY with terminal responses, resize signals and mouse events, alongside state, hit-target and rendering tests.

- No arguments showed discovery then focused the centred one-map setup. Options alone preserved four workers and extraction. Checked search including reserved shortcuts, paging, exact paths, Escape and reopening, mouse selection, function keys, invalid mip, failed texture, partial member and inspection. Tested 68×20 resize guidance and recovery to 80×24 and 125×44. A missing mapping produced an actionable failed-open message.
- Explicit audit and all-maps launches skipped setup. Starting another run during Ascent was blocked. Cancel, repeat, Asset and Shader tabs, search, inspection, sort, export, Bonsai and Rook changes worked. The Ascent asset page grouped 205 cooked-out warnings with zero errors, 1,032 complete and 205 partial meshes. Analysis completed 4,972 entries and 2,818 programs. The overall result correctly remained partial. The four-worker PTY observation took 4.65 s in the runner including 1.35 s of analysis. A comparable CLI repeat took 5.12 s including 1.07 s. These are separate executions.
- The audit showed live progress, then 177,620 entries, 162,822 programs, 1,484,087 complete components, 25,792 discard sites, 5,319 issues and 2,250 partial effects. One 155×48 observation took 35.51 s from launch to observed completion, including 35.10 s runner time and 34.45 s analysis. The timeline splits selection, group reads and processing. Worker sums appear separately. Timing includes terminal polling and the observer's settle interval. In a separate retained run report construction took 0.064 ms and building the 177,620 entry rows took 388 ms under load.
- After column fixes, searched for `cs_6_6`, sorted by cause descending and parsed the CSV. All 143 partial rows preceded the 844 complete rows. Summing their contexts reproduced 4,534 effects, 2,250 partial, 49 all-partial and 94 mixed programs. Combining search with a Complete rule and sorting by subject descending yielded exactly the independently filtered and sorted 844 full records. Compared displayed prefixes, profile and cause with CSV positions 110–144 and 442–476 respectively. A unit fixture also checks combined categorical and numeric rules with both statuses and exact CSV bytes.
- Cancelled a batch during map 2 of 30 and navigated to the first map's shader entries and back. A separate uninterrupted batch reached 30/30 in 50.94 runner seconds (51.14 s observed). The dashboard agreed on 960 levels, 74,283 programs summed by map, 1,040 warnings, 29 partial, zero failed. Extraction took 29.37 s across items and analysis took 20.66 s. The remainder includes opening, discovery and work outside the item timers. Reviewed AbilityDraft and returned to the summary.
- Unexercised interactions include a successful texture mip through the modal, every possible combination of mouse and keyboard settings, write failures during export, a real mid-batch provider failure and other terminal emulators or platforms. Headless texture controls, a same-mount recovery test and a synthetic mixed-failure report cover adjacent behaviour.

## Release measurements

Fresh processes, local files and warm OS cache after discovery, without privileged cache eviction. Wall times use elapsed clocks. Peak RSS includes the managed heap, LLVM, allocation slack and process teardown. Some initial runs overlapped compilation or another review check. These figures describe this machine and cook. Small differences do not establish a speedup.

- Before reuse, opening took 0.533 s (host 0.035, runtime initialization 0.166, mount 0.333, rounded separately), discovery 0.104 s. The first virtual package took another 0.279 s in the cohort. The 30 fresh integrated processes totalled 119.14 s. One mounted Automatic batch took 47.13 s and peaked at 1,755 MiB. Opening took 0.520 s and discovery 0.098 s. The one-participant extraction-only batch took 30.02 s and peaked at 1,493 MiB. The runs have different work and concurrency. Do not interpret their difference as pure shader cost.
- Subsequent Ascent catalog and association work in the batch took about 4 ms compared with 114 ms in the fresh process. Retain the existing per-session clean catalog. Reuse also amortizes provider initialization and warmup. Keep map outputs and deduplication local to each callback. A repeated eight-participant cohort reached 927/927 on both passes and returned to 1,465 and 1,496 MiB. A longer soak would be needed to bound long-lived allocator growth.

### Ascent scaling

Two passes in opposite participant and retention order. Each cell shows **analysis seconds / process seconds / peak MiB**. All 20 summaries agreed after excluding timings, worker count, allocation and retained byte counters. Retained graph capacity was 79,457,436 bytes. A four-participant run overlapped compilation, so both observations are shown.

| Participants | Summary 1 | Summary 2 | Retained 1 | Retained 2 |
| ---: | --- | --- | --- | --- |
| 1 | 3.49 / 7.61 / 1040 | 3.43 / 7.56 / 1024 | 3.58 / 7.78 / 1357 | 3.55 / 7.61 / 1351 |
| 2 | 1.85 / 5.72 / 1030 | 1.82 / 5.86 / 1031 | 1.94 / 5.70 / 1351 | 1.91 / 5.70 / 1392 |
| 4 | 1.91 / 6.83 / 1058 | 1.07 / 5.21 / 1038 | 1.15 / 6.00 / 1373 | 1.11 / 5.17 / 1382 |
| 8 | 0.79 / 4.96 / 1059 | 0.70 / 4.63 / 1059 | 0.82 / 4.93 / 1411 | 0.77 / 4.81 / 1383 |
| 16 | 0.63 / 4.64 / 1059 | 0.63 / 4.39 / 1080 | 0.65 / 4.69 / 1401 | 0.67 / 4.44 / 1414 |

The second summary pass improved from about 822 to 4,444 programs/s. Sixteen participants reduced analysis by only 0.066 s over eight on that pass. Keep eight as the automatic integrated budget and one for extraction. Provider operations serialize on `provider_mutex`. Detached mesh validation can overlap reads in batches of 32. The shader arena processes up to 256 entries with a 32 MiB group batching threshold and separate import and inspection passes. Reduction follows batch order. A stop request can wait for a provider call or in-flight parallel batch. Tests stopped after two levels and after partial shader processing, retaining completed counts without stale graphs.

### Full SM6 collection

Final clean build, eight participants, summary then retained. All time columns are seconds. Selection and group reads are included in analysis wall time. The final three columns sum time across workers and must not be added to elapsed time. Both runs measured 4,602,295,624 graph bytes. Summary retained zero, retained mode kept the full amount. All counts common to the starting audit and these runs agreed. The new CLI also prints the complete, mixed and all-partial compute breakdown. Both modes reproduced the published split, independently checked against the CSV.

| Mode | Process | Peak MiB | Catalog | Select | Read | Analysis | Programs/s | Import sum | Trace sum | Reflection sum |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Summary | 33.814 | 2579 | 0.1162 | 0.0652 | 4.5999 | 32.9023 | 4948.6 | 59.7627 | 23.3508 | 124.4019 |
| Retained | 39.649 | 23705 | 0.1135 | 0.0690 | 4.7606 | 34.4843 | 4721.6 | 60.7104 | 25.9077 | 134.9053 |

The comparison point under `perf` took 33.646 analysis seconds. A first uninstrumented summary run took 33.736 s (4,826 programs/s), with 0.068 s selection and 4.650 s group reads. The first retained run took 37.668 s of analysis and 43.077 s end to end under competing load. Graph capacity estimates include the graph and its vectors. Retention also keeps signatures, metadata, reflection, wrappers and entry structures. Use summary mode for inventory and narrow retained selections for binding.

Sampling the integrated audit at 99 Hz with `perf` (user CPU clock, no lost samples) attributed 8.50% to LLVM bitstream record reading, 3.54% to metadata reference tracking, 2.68% to untracking and 1.68% to malloc. A temporary aggregate timer around the managed group reads, removed after measurement, split 4.701 s for 27,821 groups into 1.008 s locating the exact owner and chunk, 0.647 s reading, 2.512 s decompressing and 0.534 s elsewhere. Serialized provider time and reflection are more important than replacing graph containers. No evidence justified another thread pool or cache.

## Structure and dependencies

- The asset library owns hosting, wrapper ranges and mounted access. Native values outlive provider buffers. Borrowed DXBC spans stay within live group storage during a batch. The shader library owns compiler objects and exposes native immutable program data. The runner owns selection, association and scheduling. The dashboard consumes snapshots and finished records. Keep default results compact and use retention deliberately. The terminal owns the UI and joins its worker on exit.
- Reviewed length and index checks at bridge, wrapper, DXBC and graph boundaries. Check ordinals before indexing, validate offset and length against the enclosing span, and retain origin checks on linked objects. The TGSM fix covers supported i32, float and half scalar or array layouts. Unsupported shapes still need explicit layout support. This review does not certify the parser for arbitrary hostile inputs.
- Public library headers remain under `include/unweave`. Dashboard application types use `include/dashboard`. Panels and widgets are private. The asset library uses the LLVM-free DXBC interface. Only the runner and shader tests consume the split import interface through `unweave_shader_batch`. Public types determine transitive dependencies. LLVM, DXC headers, hosting and TBB implementation details stay private. Explicit source lists and target-local tests remain in place.
- Keep C++23 vectors and stable integer IDs for ordered edges, spans for bounded views and existing hash indices for joins. The owning bitcode key costs a copy but outlives group buffers and checks exact equality. The 96 MiB comparison budget limits candidate container copies, not the executable index. Rebuilding map indices is measurable in milliseconds. An extra cache would add invalidation and lifetime obligations. Upstream chunk matching alone does not provide the same exact owner and index check.
- Keep LLVM's existing ADTs, dominators, LoopInfo and scalar evolution in the importer. They already model IR semantics. LLVM adds substantial build and version cost, isolated to shader builds (Apache 2.0 with LLVM exceptions). Use the vendored DXC definitions and their existing LLVM release licence for constants and operand indices. Adding the compiler would duplicate import and increase platform work. Keep oneTBB (Apache 2.0) for bounded parallel work.
- Boost.Container or Unordered could reduce allocation or lookup costs if those become dominant. MultiIndex would duplicate infrequently used views. Graph would need adapters for typed ordered operands and execution guards. DynamicBitset and ICL could help dense membership or interval proofs, but neither establishes synchronization or aliasing. Their portable Boost licence is acceptable. Extra templates, dependency management and compile time have no measured payoff here. No substantial new dependency or architectural migration is recommended.

## Verification

| Configuration or check | Result |
| --- | --- |
| Integrated Clang Release, clean preset rebuild | 16/16 CTests including nine cook tests, 15 interface header compilations, no work on immediate rebuild |
| GCC 16.2.1 Debug integrated | 16/16, dashboard control rerun after clipping change |
| Clang ASan and UBSan | 6/6 native unit and regression tests with leak detection, 10/10 integration tests with `ASAN_OPTIONS=detect_leaks=0` for CoreCLR and ICU exit allocations |
| GCC Debug shader-only | 3/3 without asset, dashboard, managed host or cook, including authored LLVM cases |
| Clang Debug extraction-only | 13/13 without LLVM lookup. Init used one participant, explicit shader request rejected. Restored integrated presets afterwards. |
| Independent consumers | Public CMake header sets, dashboard panel and widget headers in isolation, map identity and retained shader checks |

Formatting, Git whitespace checks and the strict clean Zensical build passed. No CTest skips. The clean managed build reported 606 warnings from pinned CUE4Parse sources (including nullable, hidden member, unused code and exhaustiveness diagnostics) and NU1900 because the NuGet vulnerability service index was unavailable. Package vulnerability status remains unverified. The extraction-only configure warned that the explicit LLVM find-disable variable went unused because the lookup was absent. No native warning was observed in the clean Release log. Testing was Linux-only.

Reproduce with the [development presets and local inputs](setup.md), `asset_cohort 1 2` and `asset_cohort 8 2`, then the integrated CLI with `--all-maps --until extract`, `--all-maps`, and `--audit-sm6` with and without `--retain`. For the sweep, repeat `--map /Game/Maps/Ascent/Ascent --workers N` with both retention policies. The measurements are observations. They do not set pass thresholds. Review-only instrumentation and terminal captures are excluded from the repository.
