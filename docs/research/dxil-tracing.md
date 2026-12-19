# DXIL computational tracing with LLVM

**Recommendation for [Milestone 2](../development/roadmap.md#2-standalone-shader-analysis).**
Use upstream LLVM BitcodeReader on the original DXIL bitcode. Keep LLVM IR
and analyses transient, then return an immutable graph of the computations
that callers can inspect and bind. Keep one bounded container reader and
use LLVM's signature reader directly. No DXC runtime, text parser, GPU or
translation stage is needed for the tested profiles. This resolves the
[reader choice](legacy-knowledge-recovery.md#choosing-a-representation-for-analysis).
The tracing design and [implementation plan](#implementation-plan) below
are proposals. Only import and structured access were exercised.

## Real program checks

Linux, 2026-12-19, LLVM 23.1.7, local 13.11.00.6022148 cook. A temporary
C++23 probe linked the existing Clang Release asset and run targets with
`llvm-config --libs core bitreader analysis object` (locally `-lLLVM-23`).
To reproduce, use the session setup in `tests/integration/shader.cpp`,
find each output in the SM6 archives of `shader_catalog()`, call
`read_group(archive, entry.group)`, `payload.member(archive, index)` and
`read_wrapper(member)`. Keep the group alive. Give BitReader a
`MemoryBufferRef` over the member-relative `dxil_offset, dxil_size` range.
Use a fresh context for each parse. Count instructions in the defined
entry, conditional branches, phi incoming pairs and calls by argument 0.

| Control and UE output hash | Bitcode bytes | Instructions / fast | Blocks / conditional branches | Phis / incoming pairs | Samples / output stores / discards |
| --- | ---: | ---: | ---: | ---: | ---: |
| StoneBrickWall VS `2353E9A0D9B4BA9C497F3E98DB28AF998983AE11` | 5,980 | 318 / 77 | 1 / 0 | 0 / 0 | 0 / 35 / 0 |
| StoneBrickWall PS `FDF9BECEB83DE98A70B0BC685F41ED55F143630A` | 6,704 | 464 / 203 | 8 / 3 | 16 / 32 | 7 / 4 / 0 |
| SmRocks Num PS `1615ACEF7A76E5A6E8A9C903DFBF26FA84FC4C0D` | 7,612 | 558 / 245 | 10 / 4 | 16 / 32 | 9 / 4 / 1 |

All three default parses failed with `i8 must be 8-bit aligned`. With
the callback below all three passed `verifyModule`, reported `Main`,
SM 6.6 and DXIL 1.6, and compared byte-for-byte equal to their pre-parse
inputs. Dominator and post-dominator trees built. No ordinary LLVM
load, store or GEP occurred. The VS had five `bufferLoad` calls.
VS outputs and PS inputs included TEXCOORD4 at register 4 with PS use
of xy. SV_IsFrontFace was additional rasterizer input.

The [SmRocks DXC listing](legacy-knowledge-recovery.md#worked-resource-binding-breeze-smrocks)
also has 558 instructions and 245 marked fast. LLVM exposed three Sample,
five SampleBias, one SampleLevel and 33 legacy cbuffer loads. Following
the two handle operands through annotations gave space 0 **t4/s3**
(RGBA extracted) and **t5/s4** (RGB), shared coordinates and distinct bias
values. The listing identifies input 4.xy, t4 alpha, cb3 row 7.xy and
the guarded power. The discard call's condition is `%353` but its block
also requires the true edge of `%338` (absolute COLOR1.z above a threshold).
This is a real missing dependency in an operand-only walk. The numbers
locate evidence only.

### Import contract

[D142211](https://reviews.llvm.org/D142211) explicitly anticipates DXIL.
In [LLVM 22](https://github.com/llvm/llvm-project/blob/llvmorg-22.1.0/llvm/lib/Bitcode/Reader/BitcodeReader.cpp)
and [23](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Bitcode/Reader/BitcodeReader.cpp#L4637-L4663),
`ResolveDataLayout` calls `UpgradeDataLayoutString`, applies
[ParserCallbacks](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/include/llvm/Bitcode/BitcodeReader.h)
and only then calls `DataLayout::parse`. The callback sees the tentative
layout. It matched [DXC's legacy layout](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/lib/DXIL/DxilModule.cpp#L66-L74)
on these inputs. Limit the override to this known combination.

```cpp
llvm::ParserCallbacks callbacks([](llvm::StringRef triple, llvm::StringRef layout)
                                    -> std::optional<std::string> {
    if (triple != "dxil-ms-dx" ||
        layout != "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64")
        return std::nullopt;
    auto result = layout.str();
    result.replace(result.find("i8:32"), 5, "i8:8");
    return result;
});
auto module = llvm::parseBitcodeFile(bitcode, context, callbacks);
```

Record the layout/profile and override. Leave DXC's native low-precision
layout alone. Reject unsupported profiles explicitly. Preserve the 32-bit
pointer and i1/i16/f16 alignments. Never patch, optimise or re-emit the
shader. The [DXIL specification](https://github.com/microsoft/DirectXShaderCompiler/blob/main/docs/DXIL.rst#primitive-types)
restricts i8 here to uses such as masks and metadata. An i8 class in a
binding aggregate and the opaque handle's pointer require no memory layout.
Resource addressing follows the operation, independent of LLVM struct layout.

The override **can** change i8 allocation stride (4 bytes to 1), aggregate
padding, GEP offsets and inferred alignment. BitReader itself supplies
missing load/store alignments. For genuine pointer accesses check the
original storage and indexed types, address space and explicit alignment
before trusting offsets, alias analysis or pointer folding. Require proof
of equivalent layout throughout the addressed object, including nested
fields and strides. Otherwise preserve the address expression and report
a local gap until original-layout arithmetic is supported. Do not infer
the original alignment from the upgraded instruction.

LLVM retains typed values, aggregate indices, use edges, blocks, incoming
predecessors, ordinary `dx.op.*` calls and named DX metadata. It upgrades
typed pointers to opaque pointers, legacy unsafe algebra to modern fast
flags and old memory attributes to modern effects. It can upgrade intrinsics,
casts, constant expressions and debug information. Neither numbering nor
use-list order is an identity. Resource pointer placeholders collapse to
`ptr undef`. The [metadata callback](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Bitcode/Reader/MetadataLoader.cpp#L1401-L1447)
with `getType(getContainedTypeID(id, 0))` exposed the original pointee
struct names in the probe. Capture needed type details during callbacks
(`MDType` for metadata, `ValueType` for functions). A map keyed by the resulting undef pointer
cannot distinguish rows. Use explicit resource fields for identity.

### Container and reflection

**Do not call `DXContainer::create` on arbitrary member views.** The
three DXBC starts were at addresses modulo four of 2, 1 and 1 respectively.
The first crashed in `PSVRuntimeInfo::parse` under GDB. Aligned copies
of all three containers parsed and returned the same bitcode. LLVM 23
[aligns the process address](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Object/DXContainer.cpp#L785-L815)
inside PSV0, which can shift the string table read. This is separate
from the i8 ABI issue. Direct `object::DirectX::Signature::initialize`
on the original ISG1/OSG1 payloads and direct BitReader access worked
without copies. Use those paths. Preserve PSV0 availability and range.
Its input/output masks can cross-check dependencies but cannot recover
arithmetic, handles or guards.

Move the DXBC tail of `libs/asset/src/shaders.cpp::read_wrapper` into
one LLVM-free container target owned by `libs/shader`, shared by asset
and shader. Keep UE tables, optional records and member-relative offsets
in asset. Return a checked view with part ranges relative to DXBC.
The standalone byte API calls the same checker. The integrated path can
pass the checked view directly. Keep the current total length, bounded
table, sorted contiguous coverage through EOF, no SHDR/SHEX mixed with
DXIL, single program, stage, word count, magic and bitcode bounds checks.
Use checked wide arithmetic, allow unaligned input, enforce the
[program header](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/include/dxc/DxilContainer/DxilContainer.h#L541-L573)
offset base and require a bitcode length divisible by four. Distinguish standalone
legacy programs and unknown profiles from corrupt framing.

LLVM's [part walker](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Object/DXContainer.cpp#L541-L581)
can clamp a payload with `substr` and [construct a bitcode pointer](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Object/DXContainer.cpp#L94-L108)
before checking its extent. Retain independent framing. Reject duplicate
required parts, bound signature counts and offsets, check names start
strictly inside the string table and terminate before calling `getName`.
Collect LLVM errors and verifier diagnostics per program. Verify DXIL
metadata and operation contracts separately, using DXC's
[signature, sample and handle checks](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/lib/DxilValidation/DxilValidation.cpp)
as references. This establishes structural
validity for analysis, without claiming DXC validation, signing or safe
execution of arbitrary hostile bitcode.

**Read reflection separately.** All three executable resource tables
had empty names. Each STAT part contained another DXIL program header.
The same callback in a separate context loaded and verified all three
reflection modules with `dx.typeAnnotations` and named `dx.resources`.
Examples include LocalVF vertex fetch buffers and SmRocks
`Material_Texture2D_2`, `Material_Texture2D_3` and their samplers.
Check the STAT format and bounds before reading. Join only consistent
class, space, range, kind and ID evidence. Preserve annotation field names,
types and cbuffer offsets when attributable. Missing, unfamiliar or
conflicting reflection must leave usable executable results and an
explicit uncertainty. STAT payloads were 29,236–53,324 bytes versus
5,980–7,612 bytes of executable bitcode. Decode once per distinct
reflection input and release the module promptly.

## What needs a DXIL decoder

LLVM's [metadata analysis](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Analysis/DXILMetadataAnalysis.cpp)
uses the target triple and `hlsl.shader` attributes. Its [resource analysis](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Analysis/DXILResource.cpp)
looks for LLVM DirectX intrinsics. Here the triple is `dxil-ms-dx` and
operations are external calls. [DXILUpgradePass](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Transforms/Utils/DXILUpgrade.cpp)
only drops `dx.valver` in this release. Skip these passes. LLVM's
[TableGen definitions](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Target/DirectX/DXIL.td)
feed a backend-private [operation builder](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Target/DirectX/DXILOpBuilder.cpp),
with no installed general decoder.

Use Microsoft DXC `9c9779de` as the schema reference. Start with its
[DxilConstants.h](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/include/dxc/DXIL/DxilConstants.h)
privately, pinned with its notices. It passed standalone Clang C++23
syntax checking and includes only `stdint.h`. Reuse OpCode, resource enums
and applicable OperandIndex constants. Check each overload against
[DxilInstructions.h](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/include/dxc/DXIL/DxilInstructions.h)
and [DxilOperations.cpp](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/lib/DXIL/DxilOperations.cpp).
Those helpers use DXC's LLVM fork, including obsolete call APIs. Avoid
linking it. For broader coverage [hctdb.py](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/utils/hct/hctdb.py)
can supply a single generated descriptor table from `db_dxil().get_dxil_op_table("CoreOps")`
at development time. It records IDs, class, overloads, stages, models,
operand types and constant constraints. Position 0 is the result, position
1 the opcode, so subtract one for call argument indices. Generate only if
it replaces manual descriptors. Semantics still belong in shader.

| Information | Interpretation for the first VS/PS profiles |
| --- | --- |
| Entry | Decode `dx.version`, `dx.valver`, `dx.shaderModel` and each five-field `dx.entryPoints` row (function, name, signatures, resources, properties). Check tuple shapes, nulls, version, stage and profile against the program header. Map UE frequency separately. Preserve shader flags, unknown tags and function attributes. |
| Signatures | Index by direction and element ID. Keep name, semantic index vector, component and system kind, interpolation, rows/columns, packed start, stream and usage/dynamic masks. Reconcile with container register, type, precision and masks by packed location and semantic. The exclusive mask means read on input and never written on output. Preserve unallocated/system values. `loadInput` (4) and `storeOutput` (5) use ID, relative row, column and then vertex axis or value. |
| Resources | Read the SRV/UAV/CBV/sampler lists in class order 0–3. Each row starts with ID, symbol, name, space, lower bound and count. Retain unbounded ranges, dimension, samples, component type, stride, flags, CB size and sampler kind as applicable. Cross-check module and entry references. Follow [metadata definitions](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/include/dxc/DXIL/DxilMetadataHelper.h) and [loaders](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/lib/DXIL/DxilMetadataHelper.cpp). |
| Handles | Legacy 57 uses class and range ID. SM6.6 217 supplies [lower, inclusive upper, space, class](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/lib/DXIL/DxilResourceBinding.cpp), including aggregate zero. Both carry index and nonuniform flag. [DXC lowering](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/lib/HLSL/DxilCondenseResources.cpp#L2154-L2259) already adds the lower bound. Check absolute register against range before deriving array offset. Keep heap 218 symbolic with sampler/resource heap, index and uniformity. |
| Annotations | Keep the source handle and both [property words](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/include/dxc/DXIL/DxilResourceProperties.h) of 216. Decode kind and flags, then typed component/count/samples, structured stride or CB size by kind. Propagate through select and phi with guards intact. Resolve SRV and sampler separately under the same path constraints. Sampler kind alone cannot establish addressing, filtering or the bound view. |
| Reads | Legacy 59 f32/i32 lane k reads four bytes at `16*row + 4*k`. Keep row and lane symbolic as needed. Validate packing separately for 16/64-bit overloads and min precision. Linear 58 supplies byte address and alignment. For 68/139 distinguish typed element index, raw byte index and structured `stride*index + byteOffset`. Keep mask, width, conversion and alignment. TextureLoad (66) uses integer texel, mip or sample and offsets. Never invent an element stride from the return type. |

Validate a direct `dx.op.` callee, constant i32 opcode, operation class,
overload, arity, result and argument types before positional access.
For example SampleBias (61) has 12 arguments including opcode, SRV,
sampler, four coordinates, three offsets, bias and clamp. Interpret unused
undef slots by dimension and opcode. Sample (60), Level (62), Grad (63)
and comparison forms have different tails. Keep array slice, comparison,
explicit LOD, gradients, implicit derivative requirements, bias and clamp
distinct. Return lanes 0–3 share the occurrence. Field 4 is status.

## Computations to retain

Use LLVM's SSA, CFG and analyses as the working graph. Return an owned
`Program` with typed program-local indices into contiguous nodes, ordered
operand spans and small tables for types, constants, bindings, events,
guards and diagnostics. Give each node a stable origin within the import
(entry, block, instruction ordinal and optional projection). Use IDs for
edges, including back edges. Retain the union of requested slices and
indexed sample/read computations, including intermediate operations and
their execution conditions. Keep declaration inventory separate from use.
No retained LLVM objects, duplicate expression tree per output, or textual
listing is necessary.

Expose roots by output ID/row/component and discard site, sample and read
indices, node lookup, ordered children and reachable issues. Allow reverse
uses with operand positions via an index built on demand. This lets a caller
start at a sample lane, locate intermediate consumers, trace any retained
node backwards and evaluate with a per-use substitution table. Share
definitions by identity. Never merge distinct instruction sites merely
because the operands match. A loop site can execute many times. Values,
choices and evaluation caches belong to the caller's binding and execution
context, including iteration and lane where relevant.

### Slicing algorithm

1. Walk reachable blocks from the entry. Number sites in deterministic IR
   order. Index all stores by destination and all discard calls (82).
   Seed the requested components with their stored value, destination
   indices and execution guard. Represent discard as `reach(site) AND predicate`.
   Report raw written values, write coverage and combined discard separately.
   Visible pixel coverage must account for any effective discard, even if
   its predicate has no data edge to RGB.
2. Use a worklist keyed by value and demanded projection (aggregate path or
   vector lane, plus call context if expanded). Allocate the ID before
   following operands. Use `CallBase::args`, typed instruction accessors and
   APInt/APFloat bit patterns. Route extract/insert and shuffle through
   selected lanes, track dynamic indices and possible lanes, retain select
   condition and both alternatives. Model unused, undef, poison, symbolic
   input and unsupported result distinctly. Keep sample sites once with
   lane projections. Traverse **all** coordinate, handle, index and sampling
   operands recursively, including samples driving later samples.
3. Use `DominatorTree` for reachability and [PostDominatorTree](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/include/llvm/Analysis/PostDominators.h)
   for control dependence. For each reachable edge A→B where B does not
   post-dominate A, walk from B up the post-dominator tree to, excluding,
   A's immediate post-dominator. Record the controlling edge at each real
   block. Label successors with true/false or switch cases/default, retaining
   parallel edges. Handle the virtual exit explicitly.
4. In an acyclic region, entry and its post-dominators execute unconditionally.
   For other blocks OR the recorded alternatives `reach(A) AND taken(A→B)`,
   recursively slicing the branch conditions. Share guard expressions.
   A diamond's join can be unconditional while a phi there depends on the
   branch. Pair each incoming **value and predecessor** using `PHINode`
   and guard it by `reach(pred) AND taken(pred→join)`, including direct
   edges from the branch. An unconditional predecessor jump still needs
   its predecessor's reach condition. Preserve path alternatives together.
5. For multiple writes propagate the last definition per component in block
   order, merging by incoming edge at joins and normal exits. Include an
   unwritten state. A dynamic row writes conditionally on index equality.
   Keep the individual events as well as the final value. An earlier
   overwritten write need not contaminate the final slice.
6. Use `LoopInfo` for natural loops and CFG strongly connected components
   for other cycles. Retain entry/back-edge choices, recurrence, exit tests
   and loop-carried effects. Avoid applying the acyclic reach formula across
   iterations. Mark unresolved iteration, irreducible flow or uncertain
   termination on dependent values and exit guards. Later bounded evaluation
   can step the same graph with simultaneous phi updates. Use visited sets
   and fixed-point propagation over cycles for dependencies, with explicit
   budget gaps scoped to the query.
7. For ordinary memory first prove compatible layout. Use [MemorySSA](https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/docs/MemorySSA.rst)
   with alias analysis to walk candidate clobbers. Resolve only proven
   full-cover stores with understood byte interpretation. Merge MemoryPhi
   inputs with predecessor guards. Follow addresses too. Keep live-in,
   partial overlap, may-alias and unknown writes explicit. DXIL resource
   calls require separate binding/range and effect reasoning. Do not infer
   independence of UAV or shared accesses from distinct SSA handles.

Keep unknown calls as typed nodes with known inputs. Track possible effects
on memory, outputs, discard and continuation even for unused returns.
Widen only where isolation cannot be proved. Atomics, barriers, derivatives
in divergent flow and wave/quad operations can require other invocations.
Report the site, reason and dependency path at affected roots. Preserve
unaffected siblings and alternatives. A complete symbolic trace can still
need runtime data. A missing model is a separate limitation.

### Numerical fidelity

Preserve comparison predicates including unordered cases, integer widths,
signed operations, wrap/exact flags, casts, precision, original operand
order, fast flags, `dx.precise`, shader flags and `fp32-denorm-mode`.
Follow [DxilModule::IsPrecise](https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/lib/DXIL/DxilModule.cpp#L2081-L2120).
DisableMathRefactoring and explicit precision matter. Absence of fast
flags alone establishes precision only on the preserved binary/FCmp forms.
Distinguish FMad from fused Fma, base-two Exp/Log, floor from truncation,
and Saturate's NaN-to-zero rule. Preserve dot and min/max semantics.
Use LLVM ValueTracking/KnownBits and ConstantRange for conservative integer
index bounds when assumptions hold. Keep original expressions beside
proofs. Avoid optimiser rewrites, host fast math and speculative pointer
facts. Milestone 3 can evaluate selected paths at the right widths and
label approximations for transcendental, contraction, denormal and sampling
behaviour. Bit-exact GPU replay is unproven.

## Milestone 3 consumers

Work backwards from [material resolution](../development/roadmap.md#3-material-resolution-and-integration).
Material selects by placed section, instance and static owner, feature,
quality/fallback, pass, VF, permutation, lighting and available state.
Keep alternatives when these do not select a draw. A PSO is evidence,
and its absence cannot exclude a pair. See UE 5.3.2
`Renderer/Private/BasePassRendering.cpp` (582, 2092–2160) and the
[selection rules](legacy-knowledge-recovery.md#permutations-and-actual-selection).

| Downstream query | Required shader result |
| --- | --- |
| [BasaltB and SmRocks](legacy-knowledge-recovery.md#defaults-expressions-and-referenced-objects) share Low code | Bind per child using full parameter identity, layer remap and indexed defaults. Join class/space/register through each wrapper token stream, buffer slot, layout hash and ordered typed members to expression group/ordinal. A wrapper slot alone cannot identify a CBV. Preserve separate sampler source, effective view, addressing, sRGB and mip/derivative requirements. |
| [SmRocks versus BeachTileAMoss](legacy-knowledge-recovery.md#recovered-material-operations-and-examples) | Query the exact alpha projection feeding the blend (A versus B), shared RGB occurrence, UV path and vertex colour. Keep the guarded power, raw mask, threshold, dither, discard, output alpha and PSO write/blend state distinct. Zero target alpha can accompany opaque replacement. |
| [StoneBrickWall](legacy-knowledge-recovery.md#instanced-mesh-shader-pairing-example) | Trace PS inputs to compatible VS outputs by semantic/index, packing, used components, type and interpolation, allowing rasterizer values. Follow manual SRV fetches, vertex/instance IDs, swizzles and transforms to mesh UVs, paint and overrides. Keep unknown default streams explicit. Inspect MRA.g times the Num multiplier at byte 156 (row 9.w), before later shading. |
| [Rainpipe](legacy-knowledge-recovery.md#worked-forward-calculation-foxtrot-rainpipe) | Bind diffuse, AO mask and HQ atlas independently. Retain TEXCOORD4 provenance, transformed atlas coordinates, coefficients, AO square, unlit branch, view override and TEXCOORD7. Query pre-lighting base separately from final shaded RGB. Supply missing view state symbolically. This candidate uses one HQ sample. Adding stock directional lighting would change it. |

Material should intersect exact buffer reads with [CPU preshader stores](legacy-knowledge-recovery.md#general-preshader-evaluation-and-storage)
after identifying the buffer and subtracting any leading VT region.
Evaluate reachable programs using the owner's layout and child's inputs.
Handle component offsets, packed bool bits and split doubles by field type.
Disjoint unsupported stores need not block a lane. Unknown extents or
ambiguous overlap do. Keep DXIL used size distinct from UE allocation
(SmRocks Material 364 versus 368 bytes).
`libs/cue4parse-bridge/Material.cs` flags struct tables, Preshader2 and
other additional metadata retained only in the frozen image. Extend the
asset projection if a reachable store requires them.

Source anchors in local UE 5.3.2 are `MaterialUniformExpressions.cpp`
(352–578, 854–979, 1068–1084) and private shaders
`LocalVertexFactory.ush` (403–406, 675–681, 896–903),
`MaterialTemplate.ush` (2995, 3423–3471), `LightmapCommon.ush` (132–163, 214)
and `BasePassPixelShader.usf` (853–857, 1095–1100, 1361–1419).
At Val-Viz-Lab `80d420c`, compare `trace_dxil_dependencies.py::trace_sink`,
`trace_material_sample_expressions.py::join_preshader_lane` and
`identify_forward_material_boundary.py`. Finding `B − B*M` is only evidence
for a split until pass, ordered RGB uses and transformed metallic are
established. Compilation may erase an [attribute boundary](legacy-knowledge-recovery.md#attribute-boundaries-for-material-reconstruction).
Return ambiguity instead of reconstructing an unevidenced editor graph.

## Implementation plan

Follow the [existing library boundaries](../architecture/overview.md#library-boundaries)
and keep each step buildable.

1. **Establish the standalone build and API.** Gate `libs/shader` and
   `apps/shader` independently of asset/dashboard. Find the tested LLVM
   via CMake CONFIG only for analysis. Link privately, keeping project
   C++23 and exception settings. Start with synchronous
   `analyse(span<const uint8_t>, options) -> expected<Analysis, Error>`,
   optional stage/profile expectations and output selection (default all).
   Return owned metadata, program, root statuses and diagnostics. Keep
   compiler and game types private to their owners. Test a small permitted
   VS/PS fixture with asset and dashboard off.
2. **Validate and import programs.** Extract the shared container checks,
   preserve `read_wrapper` results and truncation tests, then implement
   signature access, callback, eager parse and verification. Test shifted
   byte views, bad lengths, offsets, duplicate parts, invalid bitcode,
   unknown layouts and unsupported stages. Confirm real inputs early.
3. **Decode metadata and resources.** Implement the checked schemas above,
   including optional STAT and cross-checks. Keep reflection per container.
   Resolve handle origins and symbolic indices. Exercise zero aggregates,
   nonzero lower bounds/spaces, arrays, conflicting and stripped names.
4. **Build the result graph.** Assign deterministic site IDs, implement
   component demand, typed constants, ordered operations, sample projections,
   address expressions, intermediate traversal and per-root diagnostics.
   Prove results survive destruction of the payload, module and context.
5. **Add control and effects.** Implement guarded phi and select, switch,
   final writes, discard coverage and cycles. Add proven local memory cases
   and conservative gaps. Test a direct branch-to-join phi, nested diamonds,
   multiple exits, a conditional overwrite, a loop and an unrelated output
   beside a may-alias load or unknown call.
6. **Complete initial operation coverage.** Cover the table above and common
   scalar arithmetic, comparisons, conversions, bit operations and aggregate
   instructions. The three controls use DXIL math IDs 6, 7, 12, 21–25, 27,
   35, 36, 40, 46 and 54–56. Prioritise these, ordinary sampling, buffer
   fetch and discard. Keep unsupported opcodes and overloads visible.
   Port behavioural checks from both legacy trace test files for repeated
   samples, transitive coordinates, dynamic buffers, operand order and
   budget-independent shallow queries.
7. **Integrate selected memberships.** Extend `apps/run` beyond its current
   platform/hash sets. Index the shared catalog to **all** matching archive
   rows. Preserve cook, declaring export/resource, map, ordered ordinal,
   frozen standalone/pipeline slot, archive/entry, physical group, UE hash,
   wrapper and PSO links. Schedule selected entries by group. Intern identical
   executable bytes with stage/profile and analysis options using a digest,
   length and byte comparison. Keep one representative byte range per key
   for comparison, copying small spans out of finished groups if needed.
   Keep container signatures, validation, reflection and wrapper differences
   on their own associations. Check expectations per input even on cache hits.
8. **Connect both front ends.** Standalone CLI reads a container and
   presents selected roots, inputs, guards and gaps. Add explicit member
   selection and an analysis endpoint to the shared run request. Keep
   extraction usable alone. Extend `Run`, `Progress` and dashboard
   `src/live.cpp` with separate analysis timing, memberships, unique programs
   processed/selected, profile counts, complete/partial outputs and discard
   sites, malformed inputs and unsupported reasons. Publish batch snapshots,
   preserve per-item failures, cancellation and unavailable stages. Release
   graphs after dashboard summarisation. Headless callers can retain them.
9. **Exercise the roadmap controls.** Through CTest compare standalone
   and extracted views of the same bytes. Check the StoneBrickWall pair
   and SmRocks counts, t4/s3 and t5/s4, A alpha through the blend and
   transitive cube dependency, plus both discard predicates. Avoid SSA
   numbers. Check duplicate code with distinct wrappers and isolation of
   one unsupported dependency. Compare headless and dashboard counts.
   Skip local cases only when unconfigured.
10. **Consolidate, measure and review.** Remove superseded decoding and
    experiments. Compare deterministic results at one and eight participants
    on a deduplicated Ascent selection. Separate provider/group cost, import,
    reflection, slicing, retained graph bytes and peak RSS. Optimise measured
    bottlenecks. Update usage and limitations, verify standalone and
    extraction-only builds, clean primary Release and tests. Stop for review.

### Phase 2B retained storage

Linux x86-64 Clang Release with LLVM 23.1.7, selecting all components.
Graph storage includes the graph object and its vectors at capacity.
The program estimate also includes owned metadata, precision and handle
tables, nested vectors and heap-backed string capacities. These are KiB
of retained data. They exclude allocator overhead, shared ownership
bookkeeping, optional reverse uses, container reflection and LLVM scratch.

| Control | Nodes | Operands | Graph before review | Graph after review | Program including graph |
| --- | ---: | ---: | ---: | ---: | ---: |
| StoneBrickWall VS | 309 | 508 | 33.1 | 22.7 | 30.4 |
| StoneBrickWall PS | 522 | 962 | 58.0 | 31.3 | 43.9 |
| SmRocks Num PS | 631 | 1155 | 59.0 | 39.1 | 59.6 |

The initial vectors retained 512, 1024 and 1024 node slots respectively
at 48 bytes per node. Trimming nodes, operands and precision once at the
end of import trades a final copy for lower retained capacity. Precision
flags now share storage. The control sizes imply roughly 30–58 MiB per
thousand similar retained programs. Actual distributions, throughput and
peak memory still need a deduplicated batch measurement.

### Scale and remaining risks

[Catalog reuse](interop.md#performance-review) cut inventory and matching
from 4.87 to 0.34 seconds across two passes. That excludes bulk analysis.
The [historical cohort](legacy-knowledge-recovery.md#historical-shader-association-and-trace-counts)
had 9,739 digests. Repeated group decompression, reflection parsing,
per-output graph duplication and retaining compiler contexts are the first
risks. No throughput estimate follows from three shaders.

Keep one provider caller and bound detached batches by bytes and item count.
Use the existing oneTBB budget, one context per active import, deterministic
merge by source order and cancellation between groups/programs. With budget
B, use B native participants in a detached phase or at most B−1 during
provider overlap. At one, alternate synchronously. Retain compact shared
graphs for the selected scope. Let material narrow memberships before
analysis in Milestone 3. Avoid persistent caches initially.

Review the LLVM pin, private DXC constants dependency and shared framing
target before implementation. Remaining coverage risks are different writer
profiles, unusual precision and pointer storage, dynamic descriptors,
loop/alias effects and missing runtime or variant evidence. Extend the
decoder according to affected outputs and uses. None requires another
production reader for the demonstrated workload.
