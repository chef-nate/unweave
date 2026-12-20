# Implementation roadmap

The [architecture](../architecture/overview.md) defines the production boundaries. Each milestone delivers a usable capability through those boundaries. The dashboard grows with the libraries. Packaging completes the required pipeline. A viewer is a separate optional decision.

```mermaid
flowchart LR
    A[1. Asset extraction and dashboard] --> S[2. Shader analysis]
    S --> M[3. Material resolution]
    M --> P[4. Packaging and full run]
    P -. only if needed .-> V[5. Viewer]
```

The order reflects development and review. Standalone shader analysis remains independent of extraction at build time and runtime.

## Starting scope

| Topic | Working baseline |
| --- | --- |
| First supported inputs | Start with an existing local Windows cook, matching mappings and locally supplied compression support. Use the retained 13.11.00.6022148 cases where available. Keep network acquisition outside the first library. |
| Working scope | Use a focused Ascent sublevel during iteration and a complete Ascent map as the first scale check. Include one cross-container case and other small fixtures when they expose different semantics. Concentrate on conventional static and instanced geometry and SM6 DXIL. Inventory other data and report unsupported paths. |
| Library and hosting boundaries | Use separate asset, shader, material and package libraries. Begin with framework-dependent .NET 10 hosting in asset, a narrow C# bridge and serialized provider access. |
| Execution and UI | Share one in-process application run function. Start FTXUI with extraction. Use synchronous library calls and bounded internal parallel work. |

No further architectural decision blocks extraction. This scope does not require a particular quality level for every asset, a custom package format, a GPU renderer or a persistent cache.

## Working cycle

**Implement → Consolidate → Test → Optimise → Review** applies to each whole milestone. Test difficult algorithms as they are written. Once the library works across its intended scope, simplify its interfaces, remove temporary paths, then exercise the integrated result before optimising.

At every milestone boundary, leave the repository building with updated documentation and examples, real consumers using the production calls, focused tests passing and unsupported cases visible. Remove temporary scripts, duplicate decoders and diagnostic file dependencies. Record a short comparison of representative runs and the main remaining limitations. **Stop for user review before starting the next milestone.**

Use CTest for small algorithm checks and integration tests. Use local real assets for representative end-to-end cases. If unavailable, report those checks as skipped. Keep large game files and keys outside Git. Add a small regression case when a defect exposes an enduring rule. Reuse the same calls for headless tests and the dashboard. No second implementation is needed to validate ordinary plumbing.

## 1. Asset extraction and first dashboard

**Objective.** Deliver a C++ caller's complete path from mounted inputs to useful native scene data and independently accessible shader resources.

**Dependencies and scope.** Existing CMake, .NET and CTest setup, stock CUE4Parse `1.2.2.202612` as the initial pin, mappings, local codec support and FTXUI. Start with the [hosting experiment](../research/interop.md). Fold it into the real bridge once a provider call succeeds. Use the [field and reader inventory](../research/interop.md#extraction-requirements-for-milestone-1) to project batches. Serialize provider calls and overlap them with detached native work within the [shared budget](../architecture/overview.md#execution-and-performance).

- Identify the build, mount the PAK and IoStore set including globals, resolve cross-container imports and distinguish package, export and subobject paths. Support targeted reads and map enumeration with useful errors for mismatched inputs.
- Extract streamed level relationships, actor/component transforms, mesh LOD sections, index widths, tangent frames, UVs, paint, material overrides, original instance identities and available collision shapes. Keep collision query semantics separate from visual geometry.
- Expose texture formats, mip and bulk data, decoded ordinary images, colour and addressing metadata. Preserve raw or compressed inputs for unsupported cases. Extract lights, sky/fog/post-process properties, placement build GUIDs, lightmap transforms and distinct AO, HQ and shadow references.
- Read material parent chains, typed overrides, static choices, layer remaps where present, cached expressions, uniform programs and buffer layout. Preserve the declaring object of each resource, ordered archive membership, frozen rows, PSO state, wrapper bindings and inner shader bytes. Leave evaluation and interpretation to later libraries.
- Provide a thin extract CLI and dashboard sharing one application run function with scope selection, readable counts, missing inputs, failures, timings and stop/cancel behaviour. Future stages appear unavailable. A successful extraction requires no shader compiler.

**Deliverables.** Native asset library, usable bridge, extraction CLI, initial dashboard and a short guide to configuring local inputs. No obligatory scene dump.

**Completion checks.**

- A caller opens one session, extracts a selected object and a sublevel, closes the session and can still inspect their native data. A missing mapping or unavailable codec gives an actionable error. The same inputs can be reopened cleanly.
- Inspect the [instanced Ascent wall](../research/legacy-knowledge-recovery.md#instanced-mesh-shader-pairing-example), a painted mesh and a UV2/UV3 case. Check actual section indices, transforms and the effective slot inputs. Confirm two placements can retain different build data.
- Read a cross-container reference and a real compressed shader group. Check StoneBrickWall's ordered SM6 members and a complete wrapper span. Reject a truncated range without corrupting unrelated results.
- Run the full selected Ascent scope through headless and dashboard entry points. Compare counts and representative values with one and multiple native workers. Record mounting, decode time and memory. Explain large unsupported categories before review.

Nanite cluster reconstruction, general virtual texture assembly and full gameplay collision fidelity depend on relevant inputs. Prioritise them here if they materially block the reviewed scope. Otherwise preserve discoverability and document the gap.

## 2. Standalone shader analysis

**Objective.** Deliver program analysis that answers which inputs and calculations affect each requested output or discard condition.

**Dependencies and scope.** The public input is a byte view over a shader container. The asset library supplies real integration examples. Follow the [LLVM investigation and implementation plan](../research/dxil-tracing.md#implementation-plan). Phase 2A covers [standalone decoding](setup.md#standalone-shader-decoding) using LLVM 23 for both executable and reflection bitcode. Phase 2B adds [computational tracing](setup.md#querying-shader-computations). Phase 2C connects [integrated analysis and dashboard inspection](setup.md#integrated-shader-analysis). The [mounted cook audit](../research/dxil-tracing.md#phase-2c-cook-audit) records verification, coverage, layout findings, timings and limits for review. [Phase 2D.2A](../research/dxil-coverage.md#phase-2d2a-results) adds symbolic single-level loops, dominating array definitions, and independent runtime and validity requirements. [Phase 2D.2B](../research/dxil-coverage.md#phase-2d2b-results) adds indexed private writes, nested loops and individual exit paths. The observed vertex and pixel dependencies are complete. [Phase 2D.2C](../research/dxil-coverage.md#phase-2d2c-results) adds geometry streams, per-invocation compute effects and scoped cross-invocation limitations. The [combined engineering review](milestones-1-2.md) recommends sign-off for both milestones. Await user approval before starting Milestone 3.

- Validate DXBC part boundaries and the DXIL program, decode stage and signatures, follow handle creation and annotation, and preserve typed instructions, components and control dependencies relevant to the result.
- Build expressions and dependencies for vertex outputs, pixel outputs, discard, texture sampling, coordinate generation and buffer reads. Preserve sample identity, dynamic accesses and predicates. Identify gaps for unsupported memory, calls or control flow at the affected output.
- Analyse identical programs once across selected memberships. Keep the original links for later binding. Extend the dashboard to separate programs processed from outputs traced and distinguish unsupported profiles from malformed inputs.

**Deliverables.** Shader library with a standalone CLI, in-memory integration with asset, targeted decoder and slicing tests, and dashboard support through analysis.

**Completion checks.** Configure and exercise the standalone target without .NET or game data using a small permitted shader fixture. Analyse the same real program through a direct byte view and via extraction. For [SmRocks](../research/legacy-knowledge-recovery.md#worked-resource-binding-breeze-smrocks), identify the two relevant SampleBias occurrences, their independent handles, alpha flow and discard predicate without hard-coding SSA numbers. Check a matching vertex/pixel signature and one unsupported dependency. Time a representative deduplicated batch. No shader output should require a material object to be queried.

## 3. Material resolution and integration

**Objective.** Turn symbolic computations into behaviour for a specific material use, with explicit remaining runtime inputs.

**Dependencies and scope.** Consume the public native records from milestone 1 and analysis from milestone 2. Use a metadata-only selection operation when it substantially reduces analysis. Apply the same resolver whether the caller requests one instance or a map.

- Resolve complete parameter identities, parent overrides, layer/blend remaps, static resource ownership, quality fallback and indexed texture defaults. Match stage, VF, pass, permutation and placement conditions using available data.
- Evaluate reachable CPU preshader stores and bind constant lanes. Resolve shader texture occurrences and samplers through the appropriate wrapper and uniform layout. Distinguish the selected texture from the effective sampling state.
- Combine placement UVs, vertex colour, lighting coefficients and shader operations. Preserve separate base, opacity, discard and forward-shaded results. Retain meaningful alternatives when state is missing. Do not infer opaque output from a missing mask or apply a second lighting equation.
- Add per-use coverage and dominant missing inputs to the dashboard. Keep partial results usable for well-defined queries.

**Deliverables.** Independently callable material library and integrated execution through resolution. Include a way to inspect a selected use through the dashboard or existing CLI without requiring another application.

**Completion checks.** Use [BasaltB and SmRocks](../research/legacy-knowledge-recovery.md#defaults-expressions-and-referenced-objects) to show that shared code can bind different objects. Distinguish Moss B-alpha from SmRocks A-alpha. Recover the StoneBrickWall roughness multiplier at its actual byte offset. Exercise one missing layer remap and one ambiguous variant. Compare the [Rainpipe arithmetic](../research/legacy-knowledge-recovery.md#worked-forward-calculation-foxtrot-rainpipe) with supplied inputs, preserving unknown view state. Run a representative map and inspect the largest unresolved groups. No exact native frame match is required for these computations.

## 4. Packaging and full production run

**Objective.** Produce useful assets in existing tools from one invocation, with a clear account of behaviour the target cannot represent.

**Dependencies and scope.** Agree on the first consumer and required fidelity at the start of this milestone. Prefer glTF 2.0 for conventional scene exchange. Use GLB when size and consumer limits permit, otherwise use external resources or split deliverables along useful scene boundaries. These are final products. A consumer requiring exact custom shader behaviour may justify a different target after review.

- Map geometry, variants, hierarchy, instancing, textures, colour, alpha, normal conventions and expressible material terms into the chosen target. Decide how to handle baked lighting, collision and custom expressions with reference to the consumer.
- Surface dropped attributes or unsupported calculations. Allow clearly requested approximations where useful. Keep original native results intact. Avoid a proprietary container, sidecar protocol or baking subsystem until a concrete consumer needs one.
- Provide the pack CLI and full dashboard execution using the same run function, including early stop, final asset counts, timings, output errors and cancellation. Bound encoder memory and reuse repeated resources.

**Deliverables.** Package library, usable exports, integrated CLI and dashboard, and documented target capabilities and limitations.

**Completion checks.** From a cold start with no research outputs or caches, run a focused object and a full map through the production path. Open the output in an existing consumer such as Blender, validate the chosen format and inspect placement, scale, winding, seams, texture channels and a known override. Exercise an unsupported material and a failed write. Confirm no incomplete product is presented as successful. Compare the integrated timings with the previous milestones and address the main bottleneck before review.

## 5. Optional viewer

**Decision after packaging review.** First identify a specific question existing tools cannot answer, such as inspecting a placement's custom forward expression with adjustable view inputs. If the standard outputs and dashboard suffice, stop at milestone 4.

If approved, build a small consumer of the public libraries or final products. Keep rendering and device dependencies local to it. Deliver the agreed inspection capability on the target machine and demonstrate it on a representative case without duplicating extraction, analysis or resolution. Review it independently. No viewer target, graphics framework or renderer abstraction is proposed now.

## Decisions to defer

| When | Question and basis for deciding |
| --- | --- |
| During extraction | Which BC decoder and local codecs are needed? Change the reader only for a demonstrated incompatibility or inaccessible required field. Can measured reader costs justify bounded concurrent access? Use the [specific reader checks](../research/interop.md#concurrent-reader-access). |
| During analysis | Are legacy SM5 programs common enough in the chosen workload to justify a separate decoder? |
| During resolution | Which missing operations or variant rules materially affect coverage? Choose by affected uses and surfaces. Keep assumptions visible without waiting for unavailable runtime state. |
| Before packaging | Which consumer, export fidelity, format limits and permitted approximations matter? Test a small representative export before committing to target-specific dependencies. |
| Only after measurement or deployment needs | Persistent caching, alternative .NET deployment, GPU compute and a custom viewer. Each needs a concrete cost or user requirement. |
