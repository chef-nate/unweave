# Outstanding DXIL computations

Phase 2D.1 investigation, 20 December 2026. **Milestone 2 awaits final review.**
The investigation and [Phase 2D.2 plan](#phase-2d2-plan) below describe
the original baseline. Steps 1–7 are implemented. See the
[Phase 2D.2C results](#phase-2d2c-results) for current production coverage.

**Prioritize ordered control flow and private array contents.** A single
cloth pattern accounts for **37,812 of 42,447 partial components (89.1%)**.
Almost all its stores already have a known order. The main missing pieces
are the last value per array element, the identity of each loop visit and
the runtime condition for a valid read. A general alias solver would leave
those questions open.

The same retained control flow can support geometry emission and compute
stores. Of 987 compute programs, 725 have no loop, private allocation,
shared storage, wave operation, atomic or UAV read. Keep separate measures
for the recovery of an effect and the proof of what another invocation
can observe.

## Scope and evidence

Linux x86-64, LLVM 23.1.7, Clang Release, Unweave `038b8df`, mounted
13.11.00.6022148 cook. The [production audit](dxil-tracing.md#phase-2c-cook-audit)
is the reference for counts, layout and timings. Use
[`--workers 8 --audit-sm6`](../development/setup.md#integrated-shader-analysis)
and `--shader HASH` for an individual archive control. The audit starts at
all SM6 entries independently of map selection.

- Repeated the production group, deduplication, import, trace and inspection
  path with temporary measurements linked separately against the Release
  libraries. Within the existing storage inventory, counted instructions
  and DXIL calls by opcode and callee, then inspected LoopInfo, exiting
  blocks, ScalarEvolution and typed addresses on the verified modules.
  Counts are static sites, independent of the number of executions.
- Joined those observations to the first entry for each executable,
  its `Program::gaps` component lists and available STAT names. Compared
  loads against stores using LLVM dominance, BasicAA and MemorySSA. A
  store was counted as dominating only if it preceded the load on every
  path, including instruction order within a block. Recorded the unsigned
  maximum of the SCEV index expression separately.
- A focused metadata experiment admitted the selected CS/GS stage names
  to the existing reader, checked the model against the header and skipped
  tracing those stages. It reused the signature and STAT checks. Its results
  appear separately below. Neither experiment optimized or reserialized
  any program. No shader dumps or second decoder are needed.
- The full run matched the baseline. One UE output hash below identifies
  an example, never the interning key. STAT resource names and UE 5.3 source
  identify likely uses. These are weaker evidence than a frozen slot joined
  to a declaring material. Global shaders need not have a material map.
  Counts describe executable variants, without weighting by draws, owners
  or archive duplication. See the [Ascent slot evidence](dxil-tracing.md#ascent-loop-and-memory-review).

All 177,620 entries in 27,821 groups yielded 162,822 verified executables.
The 161,831 traced VS/PS programs include 17 without declared components.
Of 1,484,087 declared components, 1,441,640 had complete symbolic slices
across value, write and visibility. The 42,447 partial components occur
in 2,190 programs. Compute and geometry are outside that denominator.
The other 991 programs passed verification. The existing legacy i8
inventory found no affected storage. Keep the import callback and original
layout safeguards.

## Disjoint failure populations

Every partial program appears once in the following tables. The memory
column counts components with a reaching-store or layout issue within
the row. The alloca issue follows the same affected components and must
not be added again. A loop can affect exit coverage even when the raw
value is independent. Affected counts do not imply numerical sensitivity.

### Vertex

| Required support | Programs | Partial | Memory | Example UE hash |
| --- | ---: | ---: | ---: | --- |
| Cloth influence loop and fixed array stores | 1,525 | 36,644 | 36,644 | `00009DD97201AF5B84BD3FC7BDEB5BA91075FA0D` |
| Same plus runtime sine and floor recurrence | 45 | 855 | 855 | `03C8C0BCF4E70D507FE6D552E64BD0C1A151E253` |
| Same plus six-visit secondary loop | 12 | 225 | 225 | `1DD98F7EC37FDE80AAAAAC89981174AACDE1A2D2` |
| Same plus variable bone influences | 5 | 88 | 88 | `543AC507310980C2CB4A222F2317CBC0FF532A6D` |
| Sine and floor recurrence without array issue | 105 | 2,168 | 0 | `0298CED326E7B13B3266C915414B6374672BA76F` |
| Landscape neighbour LOD | 33 | 537 | 495 | `5F8171CF971226385FB3507BF4B2F5B868F30243` |
| Variable bone influences without array issue | 11 | 116 | 0 | `66BE905B17CF2BC9A731A662F28CE9B34A8A2891` |
| ShaderPrint legacy half conversion | 1 | 12 | 0 | `B72F689E0552BA14C7F4D398CAA1B595976D66E4` |
| **Total** | **1,737** | **40,645** | **38,307** | |

**Cloth.** All 1,587 programs in the first four rows declare
`GPUSkinApexCloth` and `ClothSimulVertsPositionsNormals`. Of these, 772
refer to mobile base-pass constants and 410 to mobile shadow depth
constants. The reviewed Ascent slots identify default and unlimited APEX
cloth factories. The full population includes 1,273 programs with nine
float and four i32 arrays, plus 314 with five float and four i32 arrays
(e.g. `002F9BC4A7B4D50BD6096C088A4B694432D683D2`). All arrays have five
elements. The smaller set accounts for 1,565 partial components.

The representative has a prefix of conditional influence fetches,
including phis with undefined alternatives. The compiler stores the
fields in parallel scalar arrays. The loop accumulates contributions
conditionally. On the continuing edge it fetches the next set of fields
by the incremented index. Do not mistake the number of simulated
influences for the array subscript or replace an inactive field by zero.

UE `Engine/Shaders/Private/GpuSkinVertexFactory.ush` defines the five-slot
capacity, `SetupClothVertex` and `ClothingPosition`. In
`Engine/Source/Runtime`, see `ClothingSystemRuntimeCommon/Private/Utils/ClothingMeshUtils.cpp`,
`Engine/Private/SkeletalRenderGPUSkin.cpp` and `Engine/Private/GPUSkinVertexFactory.cpp`.
The engine derives and binds a per-vertex count. Five is a capacity,
not proof of the count supplied to a standalone shader.

**Other recurrences.** The ten-block bone loop appears in 16 programs.
The eight-bit influence count in `GpuSkinVertexFactory.ush` agrees with
LLVM's upper bound of 255. Preserve the actual zero-count bypass,
weight stream, index arithmetic, matrix reads and ordered accumulation.
In the 105 standalone signed-counter cases, all have sine and round
toward negative infinity in the body. 54 have local VF resources, 45
have bone matrices and six have other bindings. These material loops
also occur alongside cloth. They extend beyond the earlier Ascent sample.
A representative six-visit secondary loop uses Perlin gradient sampling.

### Pixel

| Required support | Programs | Partial | Memory | Example UE hash |
| --- | ---: | ---: | ---: | --- |
| Floating-point atmosphere integration | 224 | 896 | 0 | `004E05EC1901A8F8415370BBD4314232253BCE7A` |
| Nested signed-counter sampling | 85 | 340 | 0 | `03DC12B0A2814285F10A184BF7A7EF33017D6909` |
| Exact counts, single level, no query or memory gap | 39 | 144 | 0 | `040743ABDF93121518FE15EB84EA0B39EF481B72` |
| Exact counts, nested | 21 | 96 | 0 | `0595562F83B4EF0380DC4A07E32DB14F096D1220` |
| Other runtime loops with one exiting block each, no nesting | 48 | 203 | 0 | `0D4629314A27DE0AAE561A7A16A0D56A5FE9BC72` |
| Multiple exiting blocks including voxel discard | 7 | 28 | 0 | `E83E9637500AE6628F776C6BFD7403D6E27AAD1B` |
| Fixed array initialization outside entry, no loop | 17 | 50 | 50 | `089A6038635969C5EEC513A04E9A6EEC7E5E1D8D` |
| MSAA position and exact loops, six with local tables | 9 | 36 | 18 | `23B6CBE8A19BD88A30A6776DF51938A24952AA19` |
| Remaining per-iteration tables and indexed updates | 3 | 9 | 9 | `9094D09F72FB06D9A075EB8DCB29AAB50D03294D` |
| **Total** | **453** | **1,802** | **77** | |

- All 224 atmosphere programs use transmittance and multiscattering LUTs,
  atmosphere constants and explicit-LOD sampling. Four CFG shapes have
  12, 20, 44 or 84 blocks in the loop, 56 programs each. Compare
  `SkyAtmosphere.usf`'s floating sample cursor. Preserve the ordered float
  comparison and step, including the possibility of non-progress.
- The 85 nested cases have a five-block outer loop and single-block
  inner loop, sine, cosine and an implicit-LOD sample. Seventy bind scene
  depth and scene colour copy. The exact-count group includes 18 programs
  with 16 outer and eight inner visits. Exact counts alone do not provide
  sampling derivatives or convergence information. The 48 other runtime
  programs include 22 with paired floating loops and ten longer
  volumetric fog variants.
- Six two-exit programs include volume and gradient sampling variants,
  e.g. `15A1877FE02E7A44A14A3958E1369F41EE1516BF`. The seventh has a
  25-block outer loop and two eight-block inner loops, with three exiting
  blocks each. The `BlockBuffer` reads and traversal match
  `Nanite/Voxel/RasterizeBricks.usf` and `Voxel.ush`. A retained graph
  check confirmed **constant true** as the discard operand. The execution
  guard is partial. Recovering the operand alone cannot recover this kill.
- The 17 acyclic programs include 11 with working colour space constants.
  The three remaining loop-memory cases include the example above,
  `CCCC7B9E6D7BDEACB277DE51882F6599ED4F2C48` (four visits), and
  `959B4F5627676328CDFA29893FF2211468F858DC` (packed weightmaps and
  layer merge data). The latter has fixed stores in a loop. The other
  two also write through a variable subscript.

The component intersection is **37,812 cloth + 495 landscape + 18 MSAA +
9 other pixel = 38,334**. Loop-only components total 4,051, including 42
landscape and 18 MSAA. Memory-only contributes 50 and half conversion
12. The loop-only label excludes memory but can still include a call gap.
The outputless clear shader below adds no components.

## What LLVM can establish

### Local memory

The 1,646 programs with memory diagnostics all have static scalar arrays
of float or i32. In the measured access paths the load or store used the
object directly or a typed two-index GEP with leading zero. No escaping
use, volatile/atomic private access, mismatched scalar or indirect pointer
base was needed. The [existing table path](../development/setup.md#querying-shader-computations)
accepts fixed initialization in the entry block. Extending it to proven
snapshots addresses much more of this cook than general pointer arithmetic.

| Read-only experiment | Result and implication |
| --- | --- |
| LLVM [promotability test][promote] | Zero promotable allocas in the affected VS/PS or CS sets. Nonzero GEPs and indexed users prevent direct mem2reg. |
| Per-array dominance and constant coverage | All 19,375 cloth arrays have stores for every index. All stores are fixed, outside loops and dominate every read. The 17 acyclic PS programs have 70 such arrays. |
| ScalarEvolution unsigned range | All 19,375 cloth loads index by the next induction value. Their upper estimate is `UINT32_MAX`. The 33 landscape stores have upper bound three for four elements. Some five-element PS tables have estimates up to seven. An estimate above capacity does not prove an invalid execution. |
| [MemorySSA][mssa] walker with BasicAA | For 20,036 private loads across the 1,646 programs, the reported clobber was a store through a different pointer SSA value. Such a candidate does not identify the selected element. CS additionally produced 20 MemoryPhi results in three programs. |
| Loop-local fixed tables | Six MSAA variants each fill two five-element tables with fixed stores dominating their uses inside the loop. Other PS and CS examples mix fixed and indexed updates. A single function-wide snapshot would be wrong. |

**Proposed fast path.** Share one checked object and use walk with
`Trace::lookup`. Accept only nonescaping storage with proven scalar
type, address space, array extent and indexing shape. Check constant
expressions as well as instructions. Require full coverage or a valid
initializer. For each element choose the last dominating store by actual
dominance and in-block order. Reject an interfering store on any incoming
path. Instruction ordinal alone cannot order blocks. Cache by proven
snapshot, keeping a shared table when all reads see the same contents.
Carry the stored value including any phi, undefined or poison alternative.
Follow a fixed lane directly. For a symbolic lookup keep the index,
extent, element candidates and their selection conditions. Range facts
can prune candidates when proved for this use. Preserve any inbounds
promise, index width, address-space index semantics and validity burden.

**Mutable path.** For these small private objects, use the existing guarded
last-definition approach per demanded element, or an equivalent persistent
state with indexed updates. Start with the declared initializer or explicit
uninitialized state. A store to `a[i]` updates lane `k` only on its executed
path when `i == k`. A load sees the latest state before that instruction.
Join predecessor states by actual edges, allocate cyclic placeholders before
following back edges, and update all loop-carried values simultaneously.
Keep dynamic reads linked to the corresponding index and memory version.
Preserve conditional overwrites, zero visits, bypasses and untouched lanes.
Build states lazily and share unchanged versions. Avoid expanding each
array into every block or duplicating a subgraph per visit.

For landscape, follow the indexed write of the neighbour LOD through
the back edge and the four fixed reads after exit. Verify the canonical
index progression, four visits and that every iteration reaches the write.
The matching `LandscapeVertexFactory.ush::GetNeighborSectionLod` also
has four neighbours. A trip count in isolation cannot prove full coverage.
Begin here before handling the mixed PS examples.

Use [MemorySSA's walker and alias queries][mssadoc] if a demonstrated
access falls outside the exact object proof. A may-clobber requires
considering both the store and the previous state. A MemoryPhi merges
possible memory versions, not element values. Escape, partial overlap,
unknown calls, byte reinterpretation, mixed address spaces and unproven
layout stay scoped gaps until justified. Never use the adjusted i8 ABI
as a source of original byte offsets. Local array rules do not apply to
thread group shared memory (TGSM) or resources.

### Loop structure and transformations

| Population with natural loops | Programs | Loops | Exact counts | All counts exact, programs | Nested, programs | Multiple exiting blocks, programs |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Partial VS | 1,736 | 1,798 | 45 | 33 | 0 | 0 |
| Partial PS | 436 | 597 | 117 | 70 | 107 | 7 |
| CS | 145 | 365 | 200 | 29 | 28 | 7 |
| GS | 2 | 3 | 1 | 0 | 0 | 0 |

Counts include other loops in a partial program, including already
understood loops. Every counted natural loop had a single latch. Some
compute loops lack a dedicated preheader. Compute nesting reaches three
levels and one loop can have four exiting blocks. One exiting block can
still have several outgoing edges. Keep the SCC fallback for irreducible
control. Use [LoopInfo][loops] for nesting, header, membership, latch,
entry and exit edges, plus dominators for reachability. Preserve switch
successor numbers and parallel edges.

[ScalarEvolution][se] distinguishes exact counts from maximum estimates.
A zero result from `getSmallConstantTripCount` means unknown. A count
describes header visits after entry. A loop bypass can still mean no
visits. An exit-specific count is conditional on taking that exit. Never
substitute a maximum, a guessed cap or an unrecorded assumption. Only
103 affected VS/PS programs (817 components) have small exact counts
for every loop, and some also require memory or operation support.

LLVM transformations have different objectives here.

- [SROA][sroa] can partition storage with known offsets and feed promotion.
  The dominant access has a variable offset. Splitting storage, introducing
  new phis or folding undefined values also requires provenance and
  preservation proofs. No need to transform the module for the measured
  fixed-store cases.
- [Loop unrolling][unroll] clones blocks and simplifies instructions.
  It can multiply sample and write sites, alter control flow and lose the
  correspondence to the original instruction. LoopSimplify, rotation and
  LCSSA can also change predecessor and exit identities. Use analysis
  results on the original IR. A bounded downstream interpreter can revisit
  the original body without generating copies.
- LLVM's SSAUpdater can insert actual IR phis. Keep its predecessor-based
  reasoning while sharing the existing graph construction for output and
  private definitions. Avoid a second mutable IR or persistent LLVM state.

## Retained semantics

Today `Graph::slice` reports reachable issue indices. It does not evaluate
the program. In `control.cpp`, cyclic reach is generally marked unresolved
and normal return is included in write coverage. The supported fixed case
is a pure isolated block with an exact count. In `trace.cpp`, phis retain
edge/value pairs and instructions carry a site and block. Unsupported
loads reach address expressions, but the actual store values and store
ordering can be absent. `Graph::uses()` indexes explicit operands only.
Removing the loop issue would hide those omissions.

### Minimum extension for review

1. Retain a compact loop description on cyclic programs, indexed by
   existing blocks and edges. Include parent, header, latch, entry and
   exiting edges, optional proven count and distinct optional bound.
   Reference existing branch/switch operands and tests. Preserve entry and
   normal return blocks explicitly and expose ordered event indices per
   block. Avoid a second CFG. Keep the current fixed-block API compatible
   with a single source of truth for counts.
2. Distinguish a block executing on a visit from a predicate summarizing
   any visit. Bind header phis to the actual predecessor, evaluate their
   incoming values against the previous state, then commit them together.
   Execute demanded operations and effects in block order. Evaluate the
   terminator once on that visit, take its edge, handle breaks and returns
   and reinitialize inner loops on each entry. Values exported from a
   loop must refer to the actual exit and the proper visit. Normal exit
   is a separate result, including possible nontermination.
3. Add explicit private definitions, address/index dependencies and ordered
   effect roots. Extend the existing read, write, discard and sample
   records where possible. A block event can point to a typed record
   instead of copying its payload. Preserve site, operands, guard, binding
   and memory predecessor. Include these edges in slicing and document
   reverse traversal. Keep value identity separate from an occurrence's
   execution. Never collapse equal samples or stores.
4. For a retained program an interpreter needs only an invocation context,
   incoming edge, loop frames, live phi/array state, output definitions
   and accumulated events. Cache by use and dynamic context when necessary.
   Fold kills over visits, distinguish normal exit, last raw value, written
   and visible coverage, and preserve previously executed external effects
   under their own rules. A loop budget exhausted during evaluation is
   inconclusive. Return a reason, never a guessed last value. LLVM and
   original bytes must already be disposable.

### Completeness contract

Keep structural recovery and input availability independent. Derive the
answer per requested root and include reachable execution, addressing,
memory and effect dependencies. Report a union for combined roots without
multiplying counts by visits.

| Result | Required evidence |
| --- | --- |
| Closed symbolic expression | All required semantics and dependencies known, no external leaves or unproved validity requirements. This still does not guarantee a finite execution or an evaluated number. |
| Runtime-dependent expression | Same semantic proof, with explicit typed inputs such as constants from buffers, sample pattern, vertex, lane or loop bound. Every transition, conditional dependency and exit is represented. A concrete iteration count is unnecessary. |
| Partial | Missing operation, state transition, feasible reaching definition, guard, effect ordering or other required dependency. Keep the responsible site, reason and affected roots. |

Track definedness and execution conditions alongside this classification.
Unwritten, unused, undef, poison and out-of-range are distinct. For
example, a symbolic index with known extent can describe a **conditional**
result if the valid branch and invalid outcome are both represented.
Do not silently assume valid input. Report such conditions separately
and retain the strict partial classification wherever invalid behaviour
or its reachability cannot be represented faithfully. Never turn an
unresolved internal dependency into an arbitrary runtime input.
Nontermination, unavailable inputs, undefined executions and evaluator
budgets should be distinguishable when requesting a value.

Use visited sets for structural traversal and propagate dependency flags
over cyclic components to a fixed point. A cycle with an unmodelled
transition is partial even when it has no explicit unsupported operand.
A complete event description can coexist with an unresolved read result.
Continue reporting existing component and discard metrics, adding counts
for conditional results, external effects, stage-specific roots and
unresolved read dependencies. Report before/after populations under a
documented contract. No percentage should improve just by changing the
definition.

## Operations and effects

The VS/PS call inventory and issue records agree. All 21 outstanding
call sites fall into three categories. Those sites also generate 21
conservative write or continuation diagnostics in 11 programs. They
account for 48 affected output components, already in the tables above.
The generic fallback in `Trace::operations` considers memory effects,
unwinding and return guarantees. The absence of an LLVM attribute is
insufficient to identify the semantics of a valid DXIL operation.

| DXIL operation | Sites / programs | Actual dependency and proposed handling |
| --- | ---: | --- |
| 75 `texture2DMSGetSamplePosition`, unsuffixed | 18 / 9 PS | Read-only query returning two float fields. Keep the multisampled resource handle, sample ID and external sample pattern. Project x/y separately. No texel colour or sampler operand. |
| 131 `legacyF16ToF32`, unsuffixed | 2 / 1 VS | Pure scalar i32 to float from the low 16 bits. Preserve the exact legacy operation, including special values. |
| 67 `textureStore.i32` | 1 / 1 PS | Guarded Texture2D UAV write in `1E6BF7B93DF10C2BC43B07E8F56ABE36354683F4`. Preserve handle, integer coordinates, value lanes and mask as an observable effect even with no outputs. |

UE `PostProcessSelectionOutline.usf` uses the sample offset when
reconstructing depth. Nine position queries occur inside loops
and nine outside them. Sample counts 2, 4 and 8 occur in both loop
shapes. Use `5DC57F47116864026D0E6DE962DA860F27A23B84` for the shape
without a table. `ShaderPrintCommon.ush` unpacks screen coordinates.
`ClearReplacementShaders.usf` writes `ClearResource`. These names and
operands match the respective controls. See [DXIL][dxil], [operation
attributes][operations], [HLSL lowering][lower], [GetSamplePosition][sample]
[f16tof32][half] and its [inverse conversion][pack].

Validate opcode, callee, overload, stage, arity, handle class/kind,
argument and result types and unused slots before assigning semantics.
Share the existing projections, resource alternatives and ordered
operands. Retain the original opcode even if later evaluation uses
APFloat. Check conversion rounding, signed zero, subnormals, infinities
and NaNs against the DXIL contract before claiming numerical parity.

A validated resource store affects UAV state. It neither produces a
signature component nor requests discard. Record its own execution
condition and preserve order relative to other effects. A later read
through a possibly aliasing view needs a memory dependency. Keep unresolved
calls conservative, including potential discard when warranted. This
separates the clear shader's current synthetic discard gap from the
real voxel traversal guard. The baseline has 25,791 complete explicit
sites of 25,792 and two partial combined discard roots. Correct handling
of the clear removes only one combined gap.

## New stages

### Shared front end

A temporary metadata-only compatibility check on all 987 CS and four GS
entries passed executable metadata, signature reconciliation and STAT
inspection with **991 available and zero diagnostics**. The additional
pixel control was checked separately for discard. This establishes
reader reuse for this cook. At the investigation baseline production rejected these stages for
computation and reported their STAT parts unchecked.

Extend `Stage`, model checks, `Options`, CLI formatting, archive frequency
checks and profile reporting consistently. Use explicit mappings between
DXIL and UE frequencies (PS 0→3, VS 1→0, GS 2→4, CS 5→5). Current
`analyse.cpp` and `metadata.cpp` use binary stage choices. Decode the
actual metadata values rather than just retaining property tag numbers.
Keep numerical flags, signature indices, handles, annotations, ordinary
SSA, branch tests, samples and buffer addressing in the existing tracer.
Retain shared declarations in summary mode only as needed for inspection.
Use the existing interning key, worker budget and program/entry separation.

Preserve component selection for VS/PS. Offer site or stream selection
for effects when implemented, with all observable roots as the default.
A request for a nonexistent signature component remains an error. Count
static events separately from component roots, runtime invocations and
dynamic emissions. A zero-component computation needs its own success
criteria.

### Compute census

The 987 single-definition modules contain 521,274 LLVM instructions,
up to 6,020 per program. All have a resource write or atomic. Five have
only atomics as external writes. There were no direct or indirect helper
calls requiring a separate interprocedural engine. Static code size says
nothing about the number of threads dispatched.

The following groups are disjoint. Each successive group may require the
earlier capabilities. The last group takes precedence over all the others.

| Additional capability | Programs | Example UE hash |
| --- | ---: | --- |
| Per-invocation SSA, branches, pure queries, resource stores | 725 | `003B23B98C6B0CEAEF94001DDD7CBBF864EB042B` |
| Add loops without private arrays | 83 | `00AB59138BE8B059A817B4AFA2A3A5A3681D4CD2` |
| Private arrays, possibly loops | 19 | `07487D6BB766F4E1C68827E3A9766706E7D6CBEC` |
| Wave operations without UAV reads, atomics or TGSM | 9 | `15998A74AE27E60FB65DAE34E3667F44846483B4` |
| UAV reads without atomics or TGSM | 14 | `2240B4CFFA6385D13873ADFDA92AF1FCFC157E07` |
| Resource atomics without TGSM | 25 | `04C33692951971815765574DAAE1EEBF7AD64F42` |
| Shared storage, including overlapping features | 112 | `0A96919E4CED961D62105BBA5E0F2062A97FC875` |

The straight-line and branching examples include structured uploads and
texture atlas generation (`6E632DFB56318907FB0FCF4405CCB7855DA6EC6D`).
The other rows include velocity tile processing, texture compression,
ribbon command generation and voxel block updates. These associations
come from resource names in the metadata check.

The first **827** candidates have no wave operations, TGSM, atomics or
UAV reads. They still require correct effects, addressing and execution
conditions. They can describe writes without proving the final contents
of a resource after all invocations. The 28 CS programs with private
allocations have 109 objects. Four have complete fixed fill patterns
within loops. Three require genuine dynamic updates, including the
compression control above, `CD9FDF9631383A607457FB384F33893D11E5A42B`
and `B90F965901718689F0FB844132E2D84DAC1ADAAC`. The latter also has
a UAV read. Test three-level nesting on
`4323804EDAAF7E2A7582678920A009813E2EFB46`.

**Operation inventory.** Counts below are static calls across unique
programs. Program counts overlap. Apart from these families the observed
calls use existing handle creation and annotation, scalar math and dot
products, legacy cbuffer reads, raw/typed buffer and texture loads,
SampleLevel, TextureGather and GetDimensions. Exercise their CS overloads,
including half and i16 operations, before claiming support. The ordinary
IR adds shared-memory atomics to the existing scalar, control and
memory instruction families. No additional DXIL call family was found.

| DXIL operation and observed overloads | Programs | Sites | Required semantics |
| --- | ---: | ---: | --- |
| 93 ThreadId, 94 GroupId, 95 ThreadIdInGroup, 96 FlattenedThreadIdInGroup, all i32 | 840 / 133 / 31 / 127 | 1,673 / 246 / 59 / 127 | Dispatch, group and local identities with axis where present |
| 130 LegacyF32ToF16, 131 LegacyF16ToF32, unsuffixed | 53 / 41 | 472 / 130 | Preserve low-half conversion and bit pattern |
| 67 TextureStore f16 / f32 / i32 | 824 total | 138 / 1,357 / 86 | 2D, 3D and 2D array coordinates, value and mask |
| 69 BufferStore f32 / i32 | 107 total | 196 / 741 | Typed element and enabled lanes |
| 140 RawBufferStore f32 / i32 | 63 total | 50 / 1,671 | Byte address or structured index plus byte offset, mask and alignment |
| 78 AtomicBinOp.i32, 79 AtomicCompareExchange.i32 | 39 / 2 | 293 / 2 | Ordered atomic event with optional use of old value |
| 80 Barrier, unsuffixed | 105 | 824 | Explicit TGSM memory fence and optional group synchronization |
| 110 WaveIsFirstLane, 111 WaveGetLaneIndex, 112 WaveGetLaneCount | 6 / 39 / 16 | 6 / 42 / 16 | Active election and lane identity/width |
| 113 WaveAnyTrue, 114 WaveAllTrue, 116 WaveActiveBallot | 5 / 5 / 1 | 5 / 5 / 1 | Active predicates and ballot words |
| 117 WaveReadLaneAt.i32, 118 WaveReadLaneFirst f32 / i32 | 32 / 26 | 2,450 / (10 + 24) | Selected or first active lane |
| 119 WaveActiveOp.i32, 120 WaveActiveBit.i32, 121 WavePrefixOp.i32 | 5 / 4 / 1 | 5 / 4 / 1 | Maximum, bitwise AND, prefix sum. Preserve operation and signedness operands where present |
| 135 WaveAllBitCount, 136 WavePrefixBitCount | 4 / 2 | 4 / 2 | Count true active predicates across the wave or on preceding lanes |

Use numeric opcodes as well as names. The last two use the `waveAllOp`
and `wavePrefixOp` callee families. Check [DXC constants][constants],
[generated operation records][operations], [validator][validation] and
[metadata schema][metadata]. Prefer these sources over maintaining a
parallel descriptor catalogue.

**Invocation and effect semantics.** All CS modules have tag 4 with
16 distinct group shapes, including 681 at 8×8×1. Tag 11 requests wave
size 32 in six programs and 64 in four. Preserve shape and wave-size
constraints. A dispatch ID combines group and local IDs with group
dimensions. [Group index][index] flattens local coordinates with x
fastest. Dispatch extent, wave composition and group membership are
different facts. Do not assume a hardware wave layout.

Record the ordered address, handle alternatives and view interpretation
on each event. Preserve typed view conversion requirements, raw alignment,
structured stride, coherence and resource-specific out-of-bounds rules.
Texture and typed writes all used mask 15. Raw/structured writes used
1, 3, 7 and 15. Do not infer written lanes from the number of arguments.
Reuse `bindings.cpp` for resource resolution. Retain SRV reads independently
of sampler identity, and keep alias assumptions explicit.

**Synchronization and unresolved reads.**

- 24 programs load from UAVs (8 texture, 95 BufferLoad and 9 RawBufferLoad
  sites, corrected by the production site count in Phase 2D.2C).
  In 23, at least one read and write or atomic share the
  same source handle SSA value before annotation. This does not establish
  overlapping addresses. Distinct handles also need not mean disjoint
  views. `4C53A11123BF3963D0008E948418E904F9F5FBAF` is the distinct-source
  control. Keep initial resource state, address predicates and candidate
  writes. Only forward a value with a proven reaching writer and no
  interfering alias.
- 40 programs use resource atomics. The 293 binops are add (262), OR (2),
  unsigned max (26) and exchange (3). Include comparison, replacement and
  old value for CAS. Of 295 operations, 233 have result users and 62
  still have observable effects without users. A shared event represents
  the read and update indivisibly. [Atomicity implies no general fence][atomic].
  Test `5C74E620A63C3D1E546D388569A5F9F822D62C2F` and
  `9679F17106A3CF24C8FBC8BB2FBAB9756E2DCF90`.
- 112 programs use 190 address-space-3 globals with 4,975 loads and
  4,811 stores, plus 45 LLVM `atomicrmw add` operations in ten programs.
  Keep group scope, typed address, memory ordering and synchronization
  scope. Track static barrier sites and dynamic instances. Mode 9 combines
  a TGSM fence and group rendezvous (806 sites). Mode 8 fences TGSM only
  (18 sites). Seven TGSM programs have no barrier, including
  `7F36020B7C49EC295B1179EF9E284EC7FF96346F`. This alone proves neither a
  race nor independence. Check lane-local access, active participation,
  order and address conflicts before resolving a read. A [divergent
  rendezvous][sync] cannot be treated as an ordinary join.
- 51 programs use [wave operations][wave]. Preserve the active set at the
  dynamic call, source lane, collective input and output relation. Handle
  inactive sources, partial waves and unspecified ordering explicitly.
  Do not materialize a copy of the CFG per lane. Use
  `09A527DF587D00C59824C99F7CC6528490FFC96E` for lane reads together
  with TGSM, and `A80633A288AE078CC432146D03CD64A0782E4A2D` for ballot,
  prefix sum and atomic effects.

These look feasible as symbolic invocation and event descriptions.
Cross-thread value dependencies need a scoped relation between reads
and feasible writers, initial state, participation and ordering. A
barrier can constrain that relation without identifying the writer.
Record possible dependencies and unknown interferers explicitly. Keep
a value partial until the relation is complete for the requested use.
LLVM MemorySSA inside one function cannot prove GPU scheduling, wave
membership or inter-group visibility.

### Geometry

All four programs have triangle inputs, stream mask 1, triangle strip
output and one GS instance (tag 1). All 99 LoadInput sites use vertex
0, 1 or 2, 33 each. There are 243 scalar StoreOutput sites, 27 EmitStream
(97) and eight CutStream (98) calls on stream zero. No EmitThenCutStream,
additional streams, shared memory or atomics occur.

| UE hash | Declared maximum | Static emits / cuts | Control |
| --- | ---: | ---: | --- |
| `2BB7AD1BD541499FB68FDC5CE8406BA0B8F8F5B8` | 3 | 3 / 0 | Straight-line triangle, close stream at return |
| `43FF4602CCFF50556E0049DBE82D565FAEBFF5E9` | 18 | 18 / 6 | Six strips, consistent with `CopyShadowMaps.usf::CopyCubeDepthGS` |
| `1D19C22270370237804ED763217667E2928D3266` | 24 | 3 / 1 | Conditional emission in runtime slice loop |
| `86639B9E52E74F131A415C26A52F0D9507C873B4` | 24 | 3 / 1 | Eight-visit loop and a separate runtime slice loop |

Both 24-vertex cases reference `VoxelizeVolumePass`, matching UE
`VolumetricFogVoxelization.usf::VoxelizeGS`. Preserve the existing
LoadInput vertex operand, enforce primitive bounds and associate signature
components with the stream. Reuse component state propagation, taking
a snapshot at each [emit][emit] and invalidating the register state
afterwards. Cut ends the current strip. Preserve event order, execution
conditions, maximum output contract and identity by site and visit.
An emitted value cannot be read from the function's final output state.
Report emission templates and their component coverage independently of
dynamic vertex counts. All four appear tractable once the loop and
event representation exists.

## Phase 2D.2 plan

The estimates below are **upper bounds for non-overlapping groups**, calculated
from the observed gaps and control shapes. They assume all earlier steps
succeed, no new dependency appears behind a previously opaque access,
and every necessary safety or definedness condition can be expressed.
They are not predictions of successful evaluation. Each count is the
maximum additional number of previously partial VS/PS components in
that cohort. Keep a frozen baseline and publish remaining gaps by cause
after each step. Effort is relative to the current tracer.

| Order | Work and prerequisite | Programs / components in scope | Effort and main risk |
| --- | --- | ---: | --- |
| 1 | Establish the root and validity contract, add typed queries, conversions and the guarded store | 1 / 12 plus one outputless PS | Medium. Misclassifying a malformed call as pure |
| 2 | Extend the table proof with dominance, last stores and explicit bounds | 17 / 50 | Medium. Conditional values, poison and unsafe out-of-range guesses |
| 3 | Retain control per loop visit for single-level loops with one exiting block, using step 2 for cloth | 2,017 / 41,351 | High. Back-edge identity, exit values and guards |
| 4 | Loop-local snapshots and mutable private definitions using step 3 | 42 / 570 | High. Stale state or incorrect reaching writes |
| 5 | Nested frames, multiple exits and discard accumulation | 113 / 464 | High. Mixing paths or iterations |
| 6 | Generalize metadata and event selection to GS and CS. Exercise GS streams, identities and CS store families | 4 GS and up to 827 CS | Medium to high. New root denominators and binding validation |
| 7 | Wave collectives, UAV reads, resource atomics and shared memory with synchronization | Remaining 160 CS | High to very high. Cross-invocation dependencies and unspecified behaviour |

### Acceptance sequence

1. Add positive and malformed signatures for 75, 130, 131 and 67 to the
   authored in-memory tests. Keep an unrelated unknown call conservative.
   Verify that neither position query nor half conversion introduces
   write/continuation effects. All 36 query components still have loop
   dependencies. Test the outputless clear as one write with address,
   mask, payload and execution guard, preserving a separate true unknown
   effect regression. Update summaries, CLI, dashboard and export together.
2. Test a late dominating fill, repeated stores to the same lane, a
   predecessor that skips initialization, an undefined phi arm, a dynamic
   index at and beyond capacity, an aliasing escape and an independent
   output. Verify table order against the 17 acyclic cases and inspect
   the 9- and 13-array cloth shapes. Do not claim the cloth components
   until control is represented.
3. Start with one scalar recurrence and two simultaneous phis, then
   signed and unsigned counters, a floating exit test, a bypass, two
   sequential loops and a conditional update. Compare a few supplied
   small iteration sequences with hand-derived values and selected
   predecessor edges after freeing the module and payload. A narrow
   test harness can check transitions without shipping an evaluator.
   Require the same site to execute with distinct per-visit inputs.
   Include an infinite or non-progressing example. Check cloth, bone,
   atmosphere, material and three table-free MSAA programs. Inspect
   position, sample coordinates, count-dependent branches and validity
   obligations, not just aggregate totals. This cohort could leave
   1,034 partial components if the first three steps fully succeed.
4. First verify the landscape store-to-read paths for all four
   neighbours. Add a skipped store, an overwritten element, a read
   before overwrite and an unknown alias. Then test the six table-using
   MSAA variants and the three other pixel cases. Distinguish a later
   iteration's state from the previous one. Check conditional forward
   progress independently of raw values.
5. Test inner-loop reentry, break, continue, multiple exit phis, switch
   edges, a return bypassing a write and repeated effective discard.
   Use the 85 nested runtime and 21 nested exact cases, the six two-exit
   programs and the voxel guard. Require a complete guard path through
   the traversal to the constant-true kill before claiming the final
   explicit discard. Repeat all earlier coverage checks.
6. Verify stage metadata and reflection first. Exercise the straight-line
   and looped GS controls. For CS start with the 725 simplest programs,
   then the 83 loop and 19 private-array variants. Check masks and
   alignment, 2D array versus 3D addressing, independent store sites,
   conditional writes and definedness of computed indices. Assert that
   a zero-output program cannot pass merely because it has no components.
   Preserve the all-output default and standalone, retained and summary
   paths. Keep new stages out of the historical VS/PS denominator.
7. Start with active-lane operations, then reads and atomic old-value
   users. Test two accesses with the same handle and distinct addresses,
   distinct views that could overlap, and an unconsumed atomic result.
   Introduce typed shared objects and fence semantics. Compare mode 8 to
   9, uniform versus conditional barriers, and a counterexample where
   another invocation may write the same location. Verify that unproved
   reads remain partial. Review the seven unfenced TGSM cases individually
   before deciding whether a narrower address or participation proof is
   worth implementing.

### Cost, verification and stopping rules

- Keep analyses transient. Construct ScalarEvolution only on functions
  with candidate loops. Reuse the dominator tree and object walk. The
  dominant cloth case has 45 or 65 scalar slots per program and 96,875
  slots across the cohort. A single 32-bit child ID per slot costs about
  0.37 MiB in aggregate, excluding nodes, guards, values and allocation
  capacity. This illustrates the benefit of sharing one snapshot. It
  is not a retained-graph size estimate.
- Store control and events once per static site. Make the acyclic fast
  path cheap. Never unroll by a runtime bound or replicate graphs by
  dispatch size. Share state per unchanged element. Measure actual
  growth of nodes, child indices, live state, issue sets and worst-case
  summaries. Profile repeated root slicing before adding any index.
  Limit work explicitly and record a scoped gap on exhaustion.
- Keep existing provider serialization, bounded batches and oneTBB arena.
  Apply the full audit outside routine tests. Compare against the
  [previous measurements](dxil-tracing.md#batch-measurements), separating
  selection, import, trace, inspection and retained memory from worker
  sums and peak RSS. Use uninstrumented builds for timings. Repeat the
  one- and eight-participant Ascent comparison, plus representative
  CS/GS members, cancellation, standalone tests, sanitizer checks and
  clean primary Release verification before sign-off.
- Gate any expansion beyond measured object shapes or loop structures
  on an identified failing root. The evidence supports attempting every
  VS/PS component, explicit kill, GS emission and CS effect site. It
  does not guarantee proof of every value in the presence of arbitrary
  descriptor aliasing, uninitialized storage, nonterminating loops,
  missing execution masks, divergent synchronization or races.
  Returning a conditional or partial result is necessary when the
  shader and supplied context do not determine a value.

**Decisions at investigation review.** The approved changes cover a shared representation of
control and effects that distinguishes loop visits, a separate validity and input
classification alongside strict dependency coverage, and explicit
per-stage effect metrics. The recommended Milestone 2 boundary is
symbolic event recovery with individually reported unresolved
cross-invocation values. Deterministic
GPU scheduling, numerical emulation and material binding are outside
this investigation.

## Phase 2D.2A results

Linux x86-64, LLVM 23.1.7, Clang Release, same mounted cook, implementation
`26068d0`. **41,461 previously partial components recovered**. The production
audit verified all 162,822 executables again and traced 161,831 VS/PS
programs. Of 1,484,087 declared components, 1,483,101 (99.934%) have
complete symbolic dependencies. No component previously complete became
partial. The 987 CS and four GS executables remain verification-only.

| Production audit | Partial components | Programs with partial components | Programs with unresolved discard |
| --- | ---: | ---: | ---: |
| Phase 2D.1, repeated | 42,447 | 2,190 | 2 |
| Operations and effects | 42,435 | 2,189 | 1 |
| Dominating private arrays | 42,385 | 2,172 | 1 |
| Single-level loops | 986 | 155 | 1 |

A temporary measurement at the existing summary call recorded first-entry
hashes and component status for the affected programs. All 2,191 original affected hashes were distinct, including
the outputless clear. Matched by hash and signature element, row and column.
Checked for new affected hashes and newly partial components within those
programs. Deduplication still uses exact executable identity. The timing
runs below omit this measurement.

### Recovery by original cohort

| Original population | Components recovered | Components remaining |
| --- | ---: | ---: |
| ShaderPrint half conversion | 12 | 0 |
| Acyclic late array initialization | 50 | 0 |
| Cloth including secondary recurrences | 37,812 | 0 |
| Other vertex material and bone loops | 2,284 | 0 |
| Atmosphere integration | 896 | 0 |
| Other single-level pixel loops without tables or queries | 347 | 0 |
| MSAA position, three without loop-local tables | 12 | 0 |
| MSAA position, six with loop-local tables | 6 | 18 |
| Landscape neighbour LOD | 42 | 495 |
| Other mutable or loop-local pixel tables | 0 | 9 |
| Nested sampling and other nested exact loops | 0 | 436 |
| Multiple exiting blocks including voxel discard | 0 | 28 |

The plan grouped whole programs by the last capability they needed.
Its 41,413 estimate excluded **48** components whose only remaining
dependency after steps 1–2 was loop control. Six MSAA alpha components
and 42 components across 12 landscape programs became complete without
forwarding a single mutable load. The real mixed controls in
`tests/integration/dxil.cpp` require a recovered component linked to
normal return alongside a still-partial sibling.

All 18 sample-position sites retain the handle, sample number and external
pattern. Both half conversions in ShaderPrint retain their low-half
operation. The outputless UAV clear has one complete resource write.
It has no discard. Of 25,792 explicit discard sites, the voxel traversal
still has one unresolved execution guard. The constant-true predicate
alone cannot establish kill coverage.

### Contract and limits

- The [public API](../development/setup.md#following-control-flow)
  stores one body per supported loop. LLVM LoopInfo, dominance, SCCs,
  irreducibility and ScalarEvolution establish shape and optional counts.
  The existing edge table supplies entry, predecessor, back and exit
  identities. No cloned blocks or separate CFG are needed. The event
  index is built on demand. The graph records return coverage separately
  from accumulated kills and per-visit values. A preceding possible kill
  or opaque continuation participates in a resource write's guard.
- The private-array proof walks all object uses. The fixed, acyclic
  stores dominating a read are ordered by dominance. Checking that the
  last of them dominates every read proves one shared snapshot. Each
  element keeps its last store site and value. No layout inference from
  i8 padding or speculative alias forwarding is involved. Mutable and
  loop-local definitions remain unresolved in 42 programs (522 components).
- The remaining 113 programs (464 components) need nested or multiple-exit
  control. These sets are now disjoint. General irreducible control stays
  conservative. No further unsupported VS/PS DXIL call family appeared.
- Across **all** components, 1,357,250 need external inputs and 1,088,786
  carry possible validity conditions, including 135,868 bounds checks and
  1,468 termination checks. The unions include partial roots. Arithmetic
  requirements include LLVM flag promises such as no NaNs or infinities.
  They flag work for the consumer and do not count numerical failures.
- Across the **41,461 recovered** components, 41,416 need external inputs
  and 41,459 carry validity conditions. These include 38,159 with bounds
  checks, 37,826 with an undef alternative and 1,004 with termination
  checks. The categories overlap. A possible undef field in an inactive
  cloth slot must stay distinct from a zero. A consumer checks only the
  selected path and visit, including the actual index and count. No
  numerical parity, input availability or unconditional termination is
  implied.

All 15 Release tests passed. The shader and dashboard unit tests also
passed with address, undefined-behaviour and leak checks. The real DXIL
and Ascent integration tests passed with address and undefined-behaviour
checks, disabling leak detection for the managed host.

Authored tests replay a supplied sample response for zero through four
visits after import. They check a conditional accumulator, simultaneous
phi swap, repeated coordinates, bypass and actual exit values. Separate
cases cover two sequential loops, signed and floating comparisons, a
missing exit, malformed operations, invalid indices, skipped definitions
and unknown effects. The real controls also cover both cloth shapes,
incremented subscripts on position paths, the 255 influence upper bound,
material sine and repeated explicit-LOD atmosphere sampling.

### Cost and retention

Warm runs with the same [measurement boundaries](dxil-tracing.md#batch-measurements).
Times are seconds. Import, trace including summaries, and reflection are
overlapping worker sums. Throughput uses unique programs per analysis
second. RSS covers the process including the managed host.

| Workload | Catalog | Selection | Groups | Import | Trace | Reflection | Analysis wall | Total wall | Programs/s | Peak MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Ascent retained, 1 | 0.124 | 0.016 | 0.167 | 0.884 | 0.413 | 2.061 | 3.592 | 7.632 | 785 | 1,362 |
| Ascent retained, 8 | 0.117 | 0.015 | 0.187 | 1.087 | 0.506 | 2.439 | 0.775 | 4.846 | 3,637 | 1,404 |
| Full SM6 summary, 8 | 0.116 | 0.068 | 4.799 | 61.441 | 25.635 | 127.360 | 34.065 | 34.782 | 4,780 | 2,539 |

The previous eight-participant full audit took 32.695 analysis seconds
with 19.983 trace worker seconds. The new summaries traverse every output
for requirements even on issue-free programs. The increase in trace work
is visible. The wall difference includes changes in import, reflection
and group time. These are individual runs. Profile repeated slicing
before introducing additional indexes.

The full audit retained zero graphs after summarization. Its cumulative
graph capacity estimate changed from 4,564,782,556 to 4,561,158,456 bytes.
A single fixed write dominating all returns needs no propagated output
state. Loops without relevant writes can forward an unchanged definition.
Ascent retained 79,348,064 bytes (75.67 MiB), up 93,956 bytes. Both
worker settings produced identical graphs and associations. Ascent
retains 495 partial components in 33 landscape VS programs, down from
918 in 57 VS programs. All selected PS and discard traces are complete.

## Phase 2D.2B results

**All 986 remaining vertex and pixel components and the last discard
guard now have complete symbolic dependencies.** On the same cook, all
177,620 entries across 27,821 groups again yielded 162,822 distinct verified
executables. Of the 161,831 supported programs, 36,900 VS account for
975,442 components and 124,931 PS for 508,645. This includes 17 programs
without declared components. All 25,792 discard sites and the single
resource write have complete dependencies. There are no remaining VS/PS
issues. The 987 compute and four geometry programs remain verification-only
and outside these totals.

### Comparison with Phase 2D.2A

Temporary measurements at the production summary boundary matched the
first entry ordinal and UE hash for each supported program to `7c43ee5`.
Compared output coordinates by element, row and column, plus combined
discard per program. No new partial root appeared. As a regression check,
the per-program fingerprints of the ordered list of previously complete
slices matched, using sorted instruction sites and DXIL opcodes within
each slice. These fingerprints check dependency presence and multiplicity.
The tests below check operand order, control and value selection.

| Original cohort | Programs | Recovered components | Runtime inputs | Possible undef | Bounds | Termination |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Landscape neighbour LOD | 33 | 495 | 495 | 495 | 495 | 0 |
| Loop-local MSAA tables | 6 | 18 | 18 | 0 | 18 | 0 |
| Other pixel tables and indexed stores | 3 | 9 | 9 | 0 | 9 | 0 |
| Nested sampling and other nested loops | 106 | 436 | 435 | 0 | 0 | 0 |
| Multiple exiting blocks, including voxel traversal | 7 | 28 | 28 | 4 | 0 | 16 |
| **Total** | **155** | **986** | **985** | **499** | **522** | **16** |

The [memory change](../development/setup.md#inspecting-dependencies)
(`d3f1bf4`) alone left 464 partial components in 113 programs and one
partial discard. The [loop change](../development/setup.md#following-control-flow)
(`b12800f`) closed those dependencies. All 986 recovered components carry
arithmetic obligations. No recovered slice reported a proven invalid
access. Across all outputs, 1,357,250 require external inputs and 1,088,786
carry potential validity conditions, both unchanged. Bounds checks rose
from 135,868 to 136,341 as private addresses became visible. Termination
checks fell from 1,468 to 1,020 as LLVM established counts or upper bounds
for additional loops. The columns overlap. A complete symbolic transition
can still have a nonterminating execution or require an unavailable input.

### What the graph establishes

- A checked object use walk still rejects escapes, volatile or atomic
  accesses and mismatched address shapes. The common dominating snapshot
  remains shared. For changing stack arrays the builder orders accesses
  within each block and applies the output register propagation algorithm
  to element definitions. Each fixed write replaces a lane. Each indexed
  write shares a single address and payload event across the possible lane
  updates. The previous definition survives a mismatch. Loads reference
  the version at the read site. Back edges bind the predecessor's complete
  state, including values written in a nested loop. Construction is bounded
  per object and independent of runtime visit counts.
- In the landscape control the four fixed neighbour reads each lead to
  an update in the header. Its index starts at zero and increments by one.
  The four proved header visits execute this store on every visit. The
  conservative slice includes the initial undefined state and symbolic
  address check. Following the actual recurrence replaces all four lanes.
  An untaken initial alternative does not invalidate the last write.
  In the MSAA control both five-element tables are rebuilt in the loop
  header. Storage lasts for the invocation. Reinitialization follows the
  actual stores. Dynamic allocation and separate lifetime intrinsics are
  outside this proof. The three other pixel controls retain per-visit
  definitions, including a load from one table feeding an indexed store
  into another.
- LoopInfo preorder records parent and innermost membership. Original
  edges describe all entries, continues and breaks. Only loop-wide
  ScalarEvolution facts can supply a count or bound. The authored nested
  switch test checks three inner entries, six body visits and two effective
  kill predicates on one path, versus three body visits and no kill on
  the early-exit path. Exit-specific values, outer register and private
  memory carry, conditional definitions, invalid stores and rejected
  aliases have independent regression checks.
- Real controls exercise the inner implicit-LOD sample, nested exact
  counts, a two-exit volume shader and the voxel traversal. The voxel
  predicate is constant true. Its **guard** reaches reflected
  `BlockBuffer` reads and exit edges from the outer and both inner loops.
  It still requires runtime data and termination and arithmetic checks.
- The graph is immutable after import. Material consumers must keep
  invocation and visit state outside it, choose the actual edge, resolve
  symbolic addresses and apply validity checks to executed events and
  selected values. Coverage establishes neither numerical GPU parity nor
  a resolved material. General aliasing, irreducible flow and loops
  without a unique latch or possible exit remain conservative. These
  private-memory rules do not establish inter-invocation visibility.

### Measurement and verification

Individually slicing every output and combined discard gave 342,427,858
node visits for 70,169,770 graph nodes before the changes. The new
totals were 342,458,973 visits and 70,170,728 nodes. Reserving slice storage and changing visited
flags alone gave no improvement. `Graph::output_requirements()` in
`0c87ef7` instead shares acyclic subexpressions within a call. Cyclic
graphs use the original visited-set algorithm. Programs with issues keep
their detailed per-root diagnostics. The measured summary calls fell from
4.35 worker-seconds at baseline and 4.08 after loop recovery to 2.32.
Every batched mask matched its individual slice on the full population.
No summary cache survives the call.

Uninstrumented Linux Release runs below use the same boundaries as
[Phase 2D.2A](#cost-and-retention). Times are seconds. Group reading
includes decompression. Import, trace including summaries, and reflection
are overlapping worker sums. Wall times include the relevant worker
and provider work. Throughput uses analysis wall time. Peak RSS covers
the whole process.

| Workload | Catalog | Selection | Groups | Import | Trace | Reflection | Analysis wall | Total wall | Programs/s | Peak MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Full SM6, 8, 2D.2A rerun | 0.109 | 0.064 | 4.537 | 58.065 | 24.135 | 120.756 | 32.197 | 32.853 | 5,057 | 2,561 |
| Full SM6, 8, 2D.2B | 0.116 | 0.069 | 4.958 | 65.409 | 25.119 | 135.902 | 35.818 | 36.533 | 4,546 | 2,576 |
| Ascent retained, 1 | 0.118 | 0.016 | 0.164 | 0.899 | 0.401 | 2.100 | 3.629 | 7.692 | 777 | 1,351 |
| Ascent retained, 8 | 0.122 | 0.016 | 0.199 | 1.234 | 0.548 | 2.786 | 0.860 | 5.182 | 3,277 | 1,405 |
| Ascent summary, 1 | 0.131 | 0.019 | 0.180 | 0.925 | 0.380 | 2.005 | 3.594 | 7.779 | 784 | 1,042 |
| Ascent summary, 8 | 0.116 | 0.016 | 0.197 | 1.223 | 0.496 | 2.553 | 0.824 | 4.963 | 3,422 | 1,061 |

The full analysis wall time grew by 3.62 seconds against this rerun and
1.75 against the earlier published run. Import and reflection each took
about 12.6% more worker time than in the rerun. Both are unchanged code.
Trace took 0.98 more worker-seconds than in the rerun and 0.52 fewer
than the published run. Individual timings do not isolate a causal wall
time change. The cumulative graph capacity estimate grew 71,496 bytes
to 4,561,229,952 bytes. Summary runs retained zero graph bytes.

All four Ascent runs had 50,913 memberships, 4,972 entries, 913 group
reads and 2,818 unique programs. All 22,179 components and 1,282 discard
sites were complete. The 1,696 components with potential bounds checks
and zero with termination checks agreed across configurations. The
retained graph estimate grew 41,740 bytes to 79,389,804 bytes (75.71 MiB).
The one- and eight-participant retained runs produced identical graphs
and associations in the integration test. The asset stage still reports
the known 205 cooked-out LODs independently of shader coverage.

The standalone Release configuration passed all three tests with asset
and dashboard support disabled and cook variables unset. After restoring
the primary configuration, a clean Release rebuild passed all 15 tests,
including real controls, dashboard consistency and cancellation.
AddressSanitizer and UndefinedBehaviorSanitizer passed on shader and
dashboard unit tests and the real DXIL and Ascent analysis tests.
Leak detection was enabled for the native tests and disabled for
the managed host as in the [test setup](../development/setup.md#native-build).

## Phase 2D.2C results

The Linux Clang Release audit of the same 13.11 cook read **177,620 entries**
in 27,821 groups. All **162,822** unique SM6.6 programs imported, verified
and produced a graph. All entries had STAT with zero inspection failures
or diagnostics. The 162,807 legacy overrides and 15 native layouts gave
zero i8 storage candidates. The audit includes all four stages through
the [same public graph](../development/setup.md#geometry-and-compute-effects).

| Stage | Entries | Programs | Observable roots | Complete | Partial |
| --- | ---: | ---: | --- | ---: | ---: |
| Pixel | 136,734 | 124,931 | Output components | 508,645 | 0 |
| Vertex | 39,895 | 36,900 | Output components | 975,442 | 0 |
| Geometry | 4 | 4 | Emits and cuts | 35 | 0 |
| Compute | 987 | 987 | Resource stores and atomics | 2,284 | 2,250 |

The 25,792 explicit discard sites, all combined discard roots and the
single pixel UAV clear remain complete. The 17 VS/PS programs with no
components still have their own count. Component masks of possible
requirements are unchanged at 1,357,250 runtime, 1,088,786 conditional,
136,341 bounds and 1,020 termination. A temporary comparison at the
production summary boundary against `e346f3e` matched all 161,831
executable identities and fingerprints of node kinds, types, sites,
block and operand indices, constants, requirements, ordered children,
component roots and combined discard ID. The comparison checks graph structure.
Numerical evaluation remains outside scope.

The four [geometry controls](#geometry) produced 27 emissions, eight
cuts and 243 complete component snapshots. Of the 35 sites, 29 require
runtime inputs and 29 carry validity checks. Output register state
follows predecessor edges and simultaneous phi transitions. After
an emission it starts unwritten again on that path. Each emission
requires a vertex budget check, including repeated visits. A cut is
an operation on the stream built by earlier executed events.

### Compute coverage

Counts are static sites in unique programs. Columns headed partial
are subsets. A program is complete here when it has observable effects,
each effect has a complete slice and continuation has no unresolved
dependencies. Store counts exclude atomics. No program had zero sites.
Five programs had only atomic external effects.

| Disjoint cohort | Programs | Complete programs | Stores | Partial stores | Atomics | Partial atomics |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Ordinary | 725 | 725 | 1,427 | 0 | 0 | 0 |
| Loops | 83 | 83 | 355 | 0 | 0 | 0 |
| Private arrays | 19 | 19 | 25 | 0 | 0 | 0 |
| Wave operations | 9 | 9 | 30 | 0 | 0 | 0 |
| UAV reads | 14 | 0 | 240 | 105 | 0 | 0 |
| Resource atomics | 25 | 6 | 1,031 | 1,013 | 219 | 170 |
| Group shared storage | 112 | 2 | 1,131 | 924 | 76 | 38 |
| **Total** | **987** | **844** | **4,239** | **2,042** | **295** | **208** |

All 4,534 effects require runtime inputs and 4,243 have possible
validity checks. Of 143 partial programs, 94 have at least one
independently complete effect. In 49 all external effects are partial.
No unsupported DXIL or LLVM instruction family was reported. Each gap
concerns a possible read value. Multiple causes can reach the same root.

| Unresolved value | Sites | Programs | Affected external effects |
| --- | ---: | ---: | ---: |
| UAV read | 112 | 24 | 660 |
| Resource atomic previous value | 233 | 27 | 1,817 |
| Shared atomic previous value | 5 | 5 | 228 |
| Shared read visibility | 4,969 | 110 | 962 |

A complete effect specifies participation, destination, operands and
the update to apply at one visit. Atomic add, OR, unsigned maximum,
exchange and compare-exchange retain the read-modify-write operation.
A consumer of its old value needs the preceding state. This separate
dependency keeps all 62 unused-result atomics observable. An atomic
effect becomes partial if a gap reaches its own arguments or guard.
There is no promise about the last writer of a dispatch.

The production graph counted 112 UAV reads including 95 BufferLoad
sites. The initial tally of 11 missed repeated calls. The 24-program
population is unchanged. The candidate list conservatively includes
all external writes, even the same site on another invocation. Resources
can have different views over the same storage. Actual intersections
require bound views, coordinates, offsets, masks and runtime control.
The distinct-view control `4C53A111` has one partial and four complete
stores. A candidate edge is a possible dependency and can overestimate
the affected set. It never proves forwarding.

The 2,575 wave calls in 51 programs operate on active participants at
the dynamic call. Width, membership and activity are runtime inputs.
A selected lane must participate. The 190 shared objects retain 4,811
stores, 4,975 loads and 45 sequentially consistent LLVM atomic adds.
The graph distinguishes 18 fence-only barriers from 806 group
rendezvous with a fence. A rendezvous adds a convergence requirement
to reachable continuation. Neither a barrier nor static order alone
identifies a unique visible writer. Candidate lists include writes and
fences for the object, including possible back edges. Check actual
visits and synchronization before narrowing them.

The seven unfenced cases separate into three patterns (UE hash prefixes).

- `09A527DF` and `4C392669` use one or two fields per flattened thread
  ID. LLVM pattern matching, closed object uses, disjoint record extents
  and a unique dominating noncyclic writer prove six reads local. Nine
  resource writes have complete slices. The address and writer remain
  inspectable.
- `7F36020B` reads another thread's record via XOR with one. Wave
  scheduling cannot establish visibility. One of two writes is partial.
- `F5EE06F6`, `082E4A17`, `AEBD1AAA` and `EF5D5BFC` use a stride of
  16 and data-dependent offsets involving float-to-integer conversions
  and loop values. Bounds on the entire shared object would still allow
  crossing a record boundary. Recovering these reads requires stronger
  range and reaching-write proofs. Three also have resource atomics.

Keep these gaps until a consumer can establish address partitioning,
participation, synchronization and interference. This also applies to
the 105 fenced programs. The retained relations support further proof
without duplicating a graph per invocation. They do not simulate GPU
execution. Material consumers can continue to bind immutable VS/PS
graphs per use. They must keep invocation and visit state separate.

### Release verification and costs

Linux Clang Release with LLVM 23.1.7, using fresh uninstrumented
`unweave-extract` processes and the same [commands](../development/setup.md#integrated-shader-analysis)
as Phase 2D.2B. Times are seconds. Import, trace and reflection are
overlapping worker sums. Analysis wall includes selection, group reads
and decompression. Throughput divides unique programs by analysis wall.
Peak RSS includes the managed host.

| Workload | Catalog | Selection | Groups | Import | Trace | Reflection | Analysis wall | Total wall | Programs/s | Peak MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Full SM6, 8 | 0.120 | 0.066 | 4.513 | 58.134 | 22.542 | 120.705 | 31.938 | 32.621 | 5,098 | 2,589 |
| Ascent retained, 1 | 0.117 | 0.015 | 0.160 | 0.872 | 0.390 | 2.042 | 3.526 | 7.391 | 799 | 1,337 |
| Ascent retained, 8 | 0.115 | 0.016 | 0.185 | 1.055 | 0.471 | 2.303 | 0.745 | 4.683 | 3,785 | 1,399 |
| Ascent summary, 1 | 0.118 | 0.016 | 0.156 | 0.887 | 0.364 | 1.948 | 3.449 | 7.413 | 817 | 1,034 |
| Ascent summary, 8 | 0.118 | 0.015 | 0.192 | 1.107 | 0.453 | 2.279 | 0.762 | 4.813 | 3,696 | 1,061 |

The [previous audit](#phase-2d2b-results) took 35.818 seconds of analysis
and peaked at 2,576 MiB. All five wall measurements were lower in this
run. Import and reflection also varied. There is no evidence of a
significant slowdown or a basis to attribute a speedup to the changes.
The extra work for shared objects and synchronization is confined to
compute. One source list per shared object and one per program with
potential UAV interference avoid repeating candidate vectors on each read.

The cumulative graph capacity estimate rose by 41,065,672 bytes to
4,602,295,624 (+0.90%). The 991 new graphs account for 37,181,692 bytes,
with a largest graph of 346,656 bytes. The balance comes from the empty
stream vector in each VS/PS graph and the expanded pixel store record.
These estimates cover graph objects and vector capacities, excluding
separately allocated strings, program metadata and allocator overhead.
Summary mode retained zero graph bytes. Ascent retained 79,457,436 bytes
(+67,632, or 24 per program). All four runs agreed on 50,913 memberships,
4,972 entries, 913 groups and 2,818 programs. All 22,179 components and
1,282 explicit discards remained complete. The established 205 asset
warnings were independent of shader analysis.

A temporary selection of all 991 new entries through the production
runner matched one-participant retained fingerprints against the
eight-participant summary audit. The comparison included ordered children,
node properties, store addressing, stream snapshots and individual
program counts. The uninstrumented audit reproduced the coverage totals.
The Ascent test also compared retained graphs and associations directly,
checked cancellation and tested a compute atomic-only member through
retained, summary and filtered dashboard export paths.

Standalone Release with cook settings unset, asset off and dashboard
off passed 3/3. Restoring the primary preset and rebuilding cleanly
passed 15/15. AddressSanitizer and UndefinedBehaviorSanitizer passed
`shader_decode`, `dashboard_controls`, `dxil_controls` and `ascent_analysis`.
Leak checking was enabled on the two native tests and disabled on the
two managed-host integrations. The build reported NU1900 for unavailable
NuGet vulnerability metadata.

[loops]: https://llvm.org/docs/LoopTerminology.html
[se]: https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Analysis/ScalarEvolution.cpp#L8548-L8585
[mssa]: https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Analysis/MemorySSA.cpp
[mssadoc]: https://llvm.org/docs/MemorySSA.html
[promote]: https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Transforms/Utils/PromoteMemoryToRegister.cpp#L66-L107
[sroa]: https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Transforms/Scalar/SROA.cpp
[unroll]: https://github.com/llvm/llvm-project/blob/llvmorg-23.1.7/llvm/lib/Transforms/Utils/LoopUnroll.cpp#L841-L1579
[dxil]: https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/docs/DXIL.rst
[constants]: https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/include/dxc/DXIL/DxilConstants.h
[operations]: https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/lib/DXIL/DxilOperations.cpp
[lower]: https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/lib/HLSL/HLOperationLower.cpp#L2995-L3018
[validation]: https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/lib/DxilValidation/DxilValidation.cpp
[metadata]: https://github.com/microsoft/DirectXShaderCompiler/blob/9c9779de3d7a60f9ff6bf7e3fdc566dd32de8956/include/dxc/DXIL/DxilMetadataHelper.h
[sample]: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/sm5-object-texture2dms-getsampleposition
[pack]: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/f32tof16
[half]: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/f16tof32
[index]: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/sv-groupindex
[atomic]: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/interlockedadd
[sync]: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/groupmemorybarrierwithgroupsync
[wave]: https://github.com/microsoft/DirectXShaderCompiler/wiki/Wave-Intrinsics
[emit]: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/emit-stream--sm5---asm-
