# Valorant cooked-asset and shader reconstruction reference

## Purpose and scope

This document captures the domain knowledge recovered from Val-Viz-Lab: cooked data formats, object relationships, decoding rules, material behaviour and shader computations. It is a reference for a fresh implementation, not a description or specification of the previous application's architecture.

The target observations refer to Windows live build `13.11.00.6022148`, branch `release-13.11`, dated 2026-11-24. The game reports UE 5.3.2.0. Use the corresponding UE 5.3.2 source as the reference for engine semantics and the observed target layouts for game-specific serialization. Patch-dependent offsets, version-specific structures and shader identities are not universal constants.

**Engineering use of evidence.** Source analysis, reverse engineering and direct inspection of the cooked data or shader bytecode are sufficient grounds for implementing a behaviour. Where the target layout or instructions agree with the engine source, use that model unless contradictory data appears. There is no requirement to reproduce a native game frame before a decoder, binding or recovered computation can be considered resolved. A shader computation may be fully understood for a particular compiled variant without knowing which variant a live frame selected; keep these separate questions. Record material assumptions and known limits locally, rather than applying a universal verification status to every finding.

The remaining uncertainty around exact runtime state (draw selection, dynamic overrides, residency, view state) matters when reproducing a specific rendered frame. It does not invalidate static reconstruction or prevent development of the extraction, analysis and packaging libraries.

## Implementation-oriented overview

The following are domain responsibilities and dependencies, not mandatory library names, intermediate formats or class definitions.

```mermaid
flowchart TD
    C[Mounted cooked containers and mappings] --> G[Scene, geometry and placements]
    C --> M[Material instances and cooked metadata]
    C --> X[Textures and bulk payloads]
    C --> S[Shader maps, ordered members and bytecode]
    C --> L[Lighting and mesh build data]
    S --> A[Shader decoding and computational analysis]
    A --> R[Resolve material behaviour and bindings]
    M --> R
    X --> R
    G --> R
    L --> R
    G --> P[Package assets and scene]
    X --> P
    L --> P
    R --> P
```

### Essential information to retain during extraction

This checklist consolidates information required by the later computations in this reference. It is a requirements guide, not an exhaustive export schema. Preserve relevant serialized fields and raw, targeted binary payloads when their interpretation belongs to a later stage; do not create a generic dump of the entire Unreal object system. All links and identifiers below are semantic, independent of any legacy JSON, glTF or intermediate file.

| Domain | Essential data and relationships |
| --- | --- |
| Cook and package provider | Game/platform/version, mappings, container and chunk identities, package IDs, original names, object class and full export/outer identity. Resolve cross-container imports and Engine packages. |
| World and levels | Persistent world, streaming references, each level occurrence and transform, actor/component ownership and attachments, relative transforms and absolute flags, instance indices/transforms, visibility/streaming metadata. |
| Mesh and section | Mesh identity, available/resident LODs, section index ranges, material-slot indices, full position/index/normal/tangent streams and handedness, every UV set, mesh and component/LOD RGBA overrides, per-instance attributes, original vertex order or a valid remap. Preserve relevant build settings including lightmap UV index. |
| Placement materials | Effective section material object, including component overrides, parent references and static-permutation ownership; do not merge different source materials merely because their converted appearance matches. |
| Material instance/base | Typed scalar/vector/texture/font and other relevant rows, complete parameter identity (FName identity and number, association, signed index), override flags, expression GUID where available, static switches and masks, layers/blends/remaps, base property overrides, cached defaults and ordered referenced-object tables. |
| Cooked material resource | Requested/available platform, feature and quality, resource-owner identity, static choices, cooked map ID and resource hash, uniform expression set (numeric/default bytes, all typed texture expressions, sampler source and layer indices, preshader bytes and result fields), uniform layout/initializer, frozen image/name patches/dependencies/pointer tables. Do not lose a nullable indexed pointer's null bit. |
| Texture | Object and class, pixel format, dimensions, actual mips, faces/slices, bulk references or payload, sRGB flag/default, addressing and filter settings, virtual data where relevant. Keep independent channels and HDR data. |
| Shader libraries | Package-store references, archive/container identity, ordered resource outputs and frequencies, group IDs and offsets, wrapped uncompressed member bytes or sufficient information to retrieve them, frozen-map membership (type/VF/permutation/pipeline/resource ordinal). The wrapper resource-table tokens, layout hashes and optional metadata matter; an isolated DXIL blob is not enough for full binding. |
| Lighting and view | Level/LOD build GUID, registry records, texture-role references, coordinate scale/bias, scale/add vectors, mesh lightmap channel, instance-specific light/shadow data, light actors/components, sky/reflection and fog/post-process properties with relevant defaults and override bits. |
| Collision (if in scope) | BodySetup shapes and local transforms, collision trace policy, profile/channel settings, complex collision data and placement ownership. Do not infer blocking behaviour from visual material opacity. |

Preserve missing, absent, unsupported and defaulted data as distinct outcomes where they affect downstream interpretation. Do not replace missing values silently with zeros, white textures or UV0. For an ordinary successfully interpreted resource, no additional evidence workflow is necessary.

### The key identity chain

```text
level occurrence → actor/component/instance → mesh LOD/section → effective material
  → material parent chain → static permutation owner + selected resource
  → frozen shader row → ordered output hash → grouped archive member → bytecode

effective material + resource uniform expressions → parameter values + texture objects
bytecode resource table + uniform layout → GPU slots/byte offsets → effective inputs
placement build GUID + mesh UVs + registry → lighting inputs
```

The same shader can be shared by several material instances with different values, textures and even different resource owners. Decode and analyse shared code once per relevant bytecode identity, but resolve instance-specific values and placement-specific inputs separately.

### What is already understood

- Conventional scene geometry, level/component transforms, section/material binding, texture storage and sampling have useful source-based rules and real target observations.
- Shader archive v1, grouped member extraction and frozen membership decoding have concrete target-specific layouts and examples. These are much more informative than shader filenames or guessed material families.
- Material inheritance, typed parameter keys, static resource ownership, preshader storage and shader-to-texture binding are understood well enough to guide implementation; some less common layouts and opcode paths remain incomplete.
- Several exact compiled material computations are recovered, including diffuse multipliers, alpha-shaped blends, roughness and candidate baked-light/AO operations. They establish the corresponding math, not a universal formula for every member of a material family.
- Cooked mesh build data and lightmap/AO atlas extraction are established. The relevant shader path determines the lighting equation; do not blindly apply stock lighting on top of output that is already lit.

The historical association survey reached 6,451 of 6,485 material uses with candidate code and traces (38,249,822 triangles). This is evidence that recovering code for the overwhelming majority of that cohort is feasible. It is not a measure of reconstructed material outputs. See the historical coverage appendix for denominators and caveats.

## Remaining technical investigation

### Before or during asset extraction

Use the [CUE4Parse extraction inventory](interop.md#extraction-requirements-for-milestone-1) for reader names, raw property access, target-specific decoding and limits of stock data. The current evidence is sufficient to start. The pinned reader widens both index formats to uint. [Preserving the original width](interop.md#source-index-width) requires exposing the flag it already reads. During normal reads, check the selected cook for omitted defaults, nonempty foliage custom data, instance reorder and lighting arrays, and any required precision lost in the reader. Preserve distinctions between missing data, serialized zeros and inherited defaults.

### During shader analysis and material resolution

- **Analysis.** Select [one DXIL reader](#choosing-a-representation-for-analysis) against the relevant profiles. Extend control, memory, dynamic indexing and derivative handling according to actual instructions. Keep unknown inputs explicit.
- **Selection.** Apply the base-pass rules below. Resolve game-specific permutation registrations, vertex factories and quality or lighting alternatives where they change a use.
- **Binding.** Apply the [UE layout and token rules](#general-buffer-and-resource-binding) and [typed preshader semantics](#general-preshader-evaluation-and-storage). Check divergent layouts, non-material buffers, absent layer remaps, collections, fonts and unusual texture resources when reached.
- **Outputs.** Follow the [material and pass boundaries](#attribute-boundaries-for-material-reconstruction). Determine which expressions survive compilation and which require dynamic lighting, sky, capture or view inputs. Avoid applying a second lighting model to an already lit output.

### At packaging or when relevant

- Determine which recovered material expressions and placement-dependent inputs can be represented by a standard package format, which can be baked without losing relevant semantics, and which require extensions or a custom renderer. Do not design the final schema solely from the legacy converted glTF.
- Investigate exact native draw state, runtime-only overrides, streaming residency and post-processing only for requirements that actually depend on reproducing those states.
- Investigate complex collision, Nanite, skeletal/spline/landscape deformation and other special geometry as required by target prevalence and project scope, rather than treating all Unreal features as mandatory.
- Keep version-dependent decoders explicit. A second cook can provide useful portability evidence when support for another patch becomes a requirement; it is not a prerequisite for implementing the pinned cook.

Source-derived rules and reproducible reverse-engineering findings already in the following sections should be used, not repeatedly re-proved.

## Source locations and conventions

Paths are relative to sibling `../val-viz-lab` at `80d420cb471ba42383f99268c9ef8ed5c4066d61` unless qualified. `X/` means `tools/extractor/`, `L/` means the legacy checkout's `local-assets/`, `R/` means `L/val-viz-material-investigation-2026-12-16/`. L files are local and often untracked. A commit alone cannot reproduce them. Older notes quote pre-`c7c01e4` filenames. Short hashes below belong to the legacy Git repository. `UE/` means sibling `../UnrealEngine-5.3/Engine/` at `072300df18a94f18077ca20a14224b5d99fee872`, `RT/` its `Source/Runtime/`, `US/` its `Shaders/Private/`. `Build/Build.version` says 5.3.2, compatible changelist 27405482. The game reports 5.3.2.0. The stock tree provides the engine reference. Riot's exact engine modifications, build options and original material graphs are unavailable.

Legacy paths and hashes are retained as source locators and useful fixtures. They are not application interfaces or files the new pipeline must produce. Historical measurements are not reruns and should not be interpreted as new pipeline metrics.

## Containers, mounting and object identity

### Pinning a cook

Use a coherent cook: container set, mappings, engine/game profile and platform must correspond. Register all containers needed for the dependency closure, not only those containing the map itself. The observed acquisition and low-level IoStore control details are retained in the appendix. The new project can consume an existing locally available acquisition; it need not reproduce the legacy download process. Prefer CUE4Parse for supported container and object reads. The binary layout notes are reference material, not a requirement to write a replacement archive parser.

| File | Role |
| --- | --- |
| `pakchunkN-WindowsClient.pak` and `.sig` | Companion archive and signature. The shipped pipeline cache is in chunk 0's PAK. CUE4Parse handles archive access; signature verification is a separate acquisition concern. |
| `.utoc` | IoStore index, container identity, chunk and compression block addressing. Use chunk IDs and the reader's block map, not package offsets directly into UCAS. |
| `.ucas` | Corresponding payload, potentially compressed or encrypted. A shader group can require separate decompression after container reads. |
| `global.utoc`, `global.ucas` | Shared script/object information needed for package decoding. Omitting the pair produced IoStore serialization failures. |
| `release-13.11_br.usmap` | External property mappings for unversioned serialization. Local SHA-256 `5ecf61d519653e2bf4e9f1d6590a8dce7401c9e15117a92ed3b9fb8d9e6d0df7`. The recorded automatic 13.09 mappings are stale for this cook. |

**Inventory correction.** Chunks 0, 1, 2, 3, 4, 10, 15, 100–104, 199 and 200 give 14 quartets plus the global pair. `docs/research/riot-container-inventory.md` reports 56 including globals, inconsistent with the actual enumeration. This full acquisition inventory does not imply that every map needs every file.

**Recorded retoc 0.1.5 probe** in that inventory. Chunk 1 ID `e05c1c7041279852`, mount `../../../ShooterGame/Content/`, compressed, signed, indexed, `PerfectHashWithOverflow`, `NoExportInfo`, Oodle, 49,326 chunks and 42,910 packages. Chunk `52119848a1d1a73900000001` yielded 79,425 bytes. Ascent had 43 map packages and 858 art assets. Shared `Environment/Asset` contributed 1,831 entries. Split's Bonsai had 45 art assets in chunk 1 despite 50 maps and 502 art assets in chunk 2. Resolve the dependency closure across mounted containers including shared chunk 0.

**Map aliases.** Under `/Game/Maps/<codename>/<codename>` the lock identifies Abyss/Infinity, Ascent/Ascent, Bind/Duality, Breeze/FoxTrot, Corrode/Rook, Fracture/Canyon, Haven/Triad, Icebox/Port, Lotus/Jam, Pearl/Pitt, Summit/Plummet and Sunset/Juliett in chunk 1, Split/Bonsai in chunk 2. Those are 13 rows. Lighting and material surveys also discuss Range in 14-map cohorts. Keep original spelling such as `Foxtrot_Art_MidLower` from exports.

### Mount and resolve

**Provider setup.** `X/ExtractorContext.cs::Open` (lineage `79b9158`), `X/HeadlessExtractor.csproj` and `X/packages.lock.json` pin [CUE4Parse and Conversion](https://github.com/FabianFG/CUE4Parse) `1.2.2.202612`. The observed configuration selects `GAME_Valorant`, DesktopMobile, case-insensitive provider lookup, `FileUsmapTypeMappingsProvider`, native Oodle support and optional zlib. Register containers, supply authorized decryption material for the observed zero GUID where required, complete post-mount and virtual-path initialization before resolving objects. The lock lacks a key fingerprint. No credential is recorded here. Missing mappings, missing imports, inaccessible data and genuinely absent properties are different outcomes.

**Source reference.** `RT/Core/Private/IO/PackageId.cpp::FPackageId::FromName` hashes the lowercased package name with CityHash64 over `NameLen * sizeof(TCHAR)` bytes excluding the terminal zero. Reproduce target character representation. A physical filename, package ID, typed IoStore chunk ID, object export path and section slot answer different questions. Resolve imports through the mounted package store and outer chain. Retain original case and require a unique export of the right class, including for `/Engine` paths (`98033c1`, `X/MaterialUniformProbe.cs::ResolveExactSoftExport`).

**Object identity example.** `X/SceneExporter.cs::AttestMountedBasaltB` checks `pakchunk1-WindowsClient.utoc`, package portion `0x3CB6FDEF58052509` and `ShooterGame/Content/Environment/Infinity/WorldMaterials/Rock/M1/Rock_M1_BasaltB_Blend_MI.uasset` against the named top-level export. The shorter BasaltB label in prose is insufficient for this join.

**Known Conversion modification.** `docs/research/material-fidelity.md`, “Export source paths”, and `L/19r9-rook-placement/scratch/converter/Writers/Gltf/GltfMaterialExporter.cs:31` show a local **Conversion** change based on `f2add6564b4b0b0a2e94bec24cdcee25d5281b9c`. It preserves `UMaterialInterface.GetPathName()` at section binding before deduplication. Plummet_Art_ASite recorded 625 primitives, 266,694 triangles and 56 paths, including two paths sharing a render index. The fact needed is the resolved source per placement. No evidence here requires that conversion format or a permanent core parser fork. Raw property rows, shader membership and frozen offsets below require additional interpretation beyond generic converted material values.

## Levels, geometry and collision

### Placement identity and transforms

**Scope and observations.** `X/SceneExporter.cs::EnumerateStreamingLevels` and `WalkComponent`, `X/CollisionBuilder.cs::ResolveWorld` and `AddInstanced`, `X/README.md`. Start at the persistent world and resolve `UWorld.StreamingLevels → ULevelStreaming.WorldAsset.AssetPathName` (package-name fallback), target world and `LevelTransform`. Follow level actors, component roots, child attachments and attached actors, deduplicating by object identity. The Ascent sample of persistent plus 15 art streams is narrower than the 43 discovered map packages. Lighting, skybox, audio, gameplay and navigation levels serve different purposes. Serialized presence alone cannot establish runtime streaming or visibility. A hidden parent is insufficient evidence for permanently removing descendants.

**Source reference.** Keep build, level occurrence, actor/component outer path, original instance index, mesh export, LOD, section and material slot. For ordinary relative attachments, transform a point in the following order.

```text
instance local → component relative → attach ancestors → streamed level → world
Mworld = Mlevel · Mparent · Mcomponent · Minstance       (column vectors)
```

UE multiplication conventions express local followed by parent as `local * parent`. Check socket frames, absolute location/rotation/scale flags, missing or cyclic parents, and per-instance space before applying that formula (`RT/Engine/Classes/Components/SceneComponent.h`). UE uses centimetres, Z up, X forward. One comparison frame used `C(x,y,z)=(-y,z,x)/100` while converted mesh coordinates used `S(x,y,z)=(x,z,y)/100`. Its transform is `C Mworld S⁻¹`. Those basis choices are arbitrary. Avoid a second axis or unit conversion. Apply inverse-transpose to normals, re-orthogonalize tangents, account for reflected winding and tangent sign, and flag singular scale. Verify nonuniform scale against engine transform composition. Landscape, spline deformation, skeletal meshes, geometry collections and world-partition placement have no comparable validation.

### Render buffers and surface attributes

**Source reference.** `RT/Engine/Public/StaticMeshResources.h`, `Rendering/StaticMeshVertexBuffer.h` under the same public directory, `RT/Engine/Private/Components/StaticMeshComponent.cpp::GetMaterial` and `Private/StaticMeshRender.cpp:2257–2272`.

1. Select a resident LOD and its render buffers. Decode the actual index width (16 or 32 bits). A section consumes `[FirstIndex, FirstIndex + 3 NumTriangles)`. Check overflow, index count, declared min/max and each vertex against the position and attribute streams. Vertex seams can share positions without sharing UVs or normals.
2. Resolve `section.MaterialIndex` through a non-null component override at that slot, otherwise the mesh material. Check Nanite-specific overrides separately. Section ordinal need not equal material index.
3. Respect packed normal versus high-precision tangent formats and half versus full float UVs. Recover tangent Y as `cross(Z.xyz, X) * Z.w` from the decoded basis (`US/LocalVertexFactory.ush`). Preserve every cooked UV set before assigning semantics.
4. For an LOD colour override every section's maximum referenced index must fit. Otherwise examine the mesh colour buffer. Preserve RGBA and source indices before any splitting. Distinguish absent data, synthesized white, authored white, and an interpolator compiled out of a shader.

**Vertex fetch (UE model).** `RT/Engine/Private/LocalVertexFactory.cpp::GetVertexElements`, `US/LocalVertexFactory.ush`, `tools/lib/shaders/model_ue_static_mesh_vertex_inputs.py` and `tests/test_model_ue_static_mesh_vertex_inputs.py`. With N packed attribute pairs, fixed fetch uses `ATTRIBUTE[4 + min(i div 2,N−1)]`, xy for even i, zw for odd. With odd channel count, the final zw requires declaration/RHI evidence. Manual fetch for n positive channels uses `n*(vertexOffset+VertexId)+min(i,n−1)`. A synthetic three-channel case separates repeated final pairs from repeated UV2. Vertex attributes, vertex output signatures and pixel inputs need an explicit link.

**Observed examples.** `L/uv-channel-source-evidence-20261216/manifest.json` (`5a6aaef`) identifies UV2 on `Tree_2_ArborvitaeLeaves` in Ascent_Art_VistaDef and UV3 on `Shell_9_BackPathToBWallRightDuB` in Canyon_BackPathToB. `docs/research/vertex-colour.md` (`39c61d5`, `05ce70f`) records Ascent `Roof_1_GalleryModularRoofA` with 1,185 colours, 248 distinct BGRA values and 242 distinct alpha values spanning 0–255 and just eight nonwhite RGB entries. `Shell_1_AtkSpawnBFoundation` has 942/958 nonwhite, including (128,140,128,0). `Tree_0_BeechCanopyFoliage` has 2,505 positions and zero mesh colours. Alpha can carry blend weight. The shader determines which colour lanes are used.

### Collision and Nanite limits

**Scope and observations.** `docs/research/collision-feasibility.md` (`46ecebe`) sampled 400 of 1,212 unique placed Ascent meshes. All had conventional LODs, zero observed Nanite input triangles and no NavCollision. The scene path selected conventional geometry despite a separate Nanite-first mesh option. Nanite decoding is outside this sample; ordinary LODs cover the meshes studied. 170 meshes had `BodySetup.AggGeom`, with 174 convex hulls and 3,938 vertices. 399 had opaque PhysXPC blobs. 323 specified `CTF_UseComplexAsSimple` and 77 Default. The opaque blobs still need interpretation if complex collision decoding is in scope.

**Scope and observations.** `X/CollisionBuilder.cs::ExtractConvex/ExtractBoxes/ExtractSpheres/ExtractSphyls` and `X/COLLISION.md`. Transform convex vertices, oriented boxes, sphere centres/radii and capsule axes/lengths through element, instance and component frames. Keep analytic shape parameters separate from arbitrary tessellation. A 100×100×200 cm sorted extent within 0.5 cm was a placeholder heuristic. The 16-level Ascent observation counted 2,598 simple placements, 2,388 complex-only, 2,379 hulls, 384 boxes, three capsules and zero spheres. Counts of placements and shapes differ.

**Unresolved gameplay classification.** QueryOnly, QueryAndPhysics and QueryAndProbe allow queries. Blocking additionally depends on collision trace policy, enabled elements, response channels, profile defaults and runtime changes. Visual opacity and line-of-sight collision are independent. In Ascent_Gameplay the 13 `BP_LevelBlockingVolume_C` actors had no serialized owned shapes. The 19 boxes belonged to `Volume_PreventAbilityPlacement_Box_C`. Check ownership, construction/default data and target channel before attributing a blocker. Missing evidence stays unknown.

## Textures and sampling

### Cooked platform data

**Source reference.** [CUE4Parse texture readers at the identified source revision](https://github.com/FabianFG/CUE4Parse/tree/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c/CUE4Parse/UE4/Assets/Exports/Texture), `UTexture2D.cs`, `UTexture.cs::DeserializeCookedPlatformData`, `FTexturePlatformData.cs` and `FTexture2DMipMap.cs`. The source revision is a reference for the package behaviour. Check the actual CUE4Parse revision chosen for the new project when relying on version-specific reader behaviour.

| Ordinary cooked UE5 record | Interpretation |
| --- | --- |
| Cooked flag, platform entries | Read pixel-format FName until None. The UE5 skip displacement is i64 relative to the skip field start. Check end against archive bounds. The reader tries a format while its selected format is unknown. |
| Platform payload | Account for version-specific derived-data fields in 5.2+, then i32 width, height, u32 packed flags (bit 31 cube, 30 optional data, 29 CPU copy), format FString and conditional payloads. |
| Mip chain | i32 FirstMipToSerialize, counted mips with conditional FByteBulkData then i32 X,Y,Z in this path. Resolve inline versus external bulk through the package provider. |
| Virtual payload | Version-gated virtual-texture flag and built data. Ordinary mip decoding alone cannot assemble tiled images. |

Keep original dimensions, actual resident mip size, slice and format separate. The reader can replace reported dimensions with those of mip zero or virtual data. `GetFirstMip` finds a valid bulk payload and `GetMipBySize` can fall back. Check what actually arrived. A missing high mip is different from a genuinely low-resolution source. Cubemap faces, volume slices and 2D arrays require typed addressing. `R/Report.md` records 7,758 2D and 32 cube occurrences in one cohort. This is a count of uses, not unique images.

**Pixel-format layout.** `RT/Core/Private/Misc/PixelFormat.cpp`. For a tightly packed conventional BC slice use `ceil(width/4) × ceil(height/4) × bytesPerBlock` even below 4×4. Check padded pitch and all faces/depth separately.

| Format | Bytes | Information to preserve |
| --- | ---: | --- |
| DXT1 / BC1 | 8/block | RGB endpoints and possible cutout alpha mode |
| BC4 | 8/block | Single scalar, notably AO red |
| DXT5 / BC3 | 16/block | RGB and independent alpha, including lightmap luminance |
| BC5 | 16/block | Two channels, often normal XY |
| BC7 | 16/block | Mode-dependent colour and alpha |
| PF_FloatRGBA | 8/texel | Four half floats, including HDR range |

**Scope and observations.** `X/CookedTextureEvidence.cs`, `X/SceneExporter.cs::EncodeTexturePng` and `L/material-hq-atlas-verification/verify.json` support exact straight RGBA comparisons on the measured atlases. The Conversion dependency used AssetRipper.TextureDecoder 2.6.2. Preserve RGB even under zero alpha. A colour image may supply independent blend data in A. Channel repacking, inferred ORM/MRA roles, Y inversion and colour quantization need separate justification (`docs/research/material-extraction-audit.md`). For the common two-channel normal path `US/Common.ush::UnpackNormalMap` gives `xy=2*rg−1`, `z=sqrt(saturate(1−dot(xy,xy)))`. Check the ag or ra alternatives under DXT5_NORMALMAPS / LA_NORMALMAPS and the tangent basis before applying that formula.

### Effective sampling

**Source reference.** `RT/Engine/Private/Materials/MaterialUniformExpressions.cpp:1068–1084` and `RT/Engine/Private/Rendering/Texture2DResource.cpp:87–96`. Check the expression's sampler source. It can select asset settings or shared world-group wrap/clamp. Per-axis addressing may wrap, clamp or mirror. Retain sampler, SRV format/view, resource, mip range, coordinates, gradients, offsets, bias and comparison mode separately. `UTexture` defaults SRGB to true in the inspected reader. Distinguish a missing serialized flag from an explicit value and the effective GPU view.

For ordinary normalized bilinear sampling use `p=uv*size−0.5`, floor p for the lower neighbour and its fractional part for weights. Address all four neighbours separately. For sRGB RGB, convert each encoded tap x to linear with `x/12.92` for `x≤0.04045`, else `((x+0.055)/1.055)^2.4`. Alpha and linear masks bypass that transfer. Then interpolate. Trilinear sampling mixes adjacent filtered mip results. Implicit LOD depends on screen derivatives, texture size and sampler constraints. SampleBias adds a bias, SampleLevel supplies a level, SampleGrad supplies derivatives. A single UV cannot reproduce all three.

**Numerical examples.** `tests/rendering/test_texture_transfer.cpp:454–668` and `R/checks/rain.py`. The half blend of black and white is 0.5 linear, whereas decoding the encoded midpoint gives about 0.214. Byte 128 represents about 0.502 as a scalar and 0.216 as sRGB colour. Negative and >1 UVs occur on BasaltB. Clamping all layers to [0,1] destroys tiling.

**Unresolved for Valorant.** `RT/Engine/Private/VT/VirtualTextureBuiltData.h:45–209` describes per-layer codecs, tile offsets, sparse Morton addressing, borders and physical extent `tileSize+2*border`. Reconstruct valid pages per mip/layer, remove borders and crop edge tiles. Missing pages and runtime virtual textures require separate treatment. Generic support reported in `docs/research/asset-sources-round3.md` lacks a verified complete target reconstruction or runtime page residency.

## Materials, inheritance and resource ownership

### Material and compiled resource identities

| Identity | Determines | Insufficient by itself for |
| --- | --- | --- |
| Placed section and effective material export | Query instance, including component overrides | Compiled variant or draw |
| UMaterialInstanceConstant parent chain to UMaterial | Overrides, inherited base properties, cached expressions | Which ancestor supplies code |
| First static-permutation owner or root, selected resource slot | Uniform set, platform, feature and quality | Child override values |
| Cooked map ID hash, resource hash, frozen image digest | Different evidence about compilation identity, ordered outputs and serialized content | Unique material or live pipeline |
| Vertex factory, shader type, permutation, optional pipeline | Frozen shader row | Live draw without pass/placement state |
| Stage output hash and member bytes | Compiled code and its wrapper | Descriptor contents, constants, samplers or visibility |

**Source reference.** `RT/Engine/Private/Materials/MaterialInstance.cpp`, `FMaterialInstanceResource::GetParameterValue`, `UMaterialInstance::GetMaterialResource`, `X/RawMaterialParameters.cs::ReadDirectRows` and `X/MaterialParameterReader.cs::ReadBaseOverrides` (`b2585b8`). Walk from the queried object through exact parent exports. Report cycles, unresolved parents and truncated chains separately from reaching a base. The semantic key includes **kind, FName comparison identity and number, association and signed index**. Preserve spelling, legacy name, expression GUID, row provenance, override flag and raw value for comparison. A GUID by itself cannot substitute for the runtime key. A common global is association 2, index −1, FName number 0. Missing identity fields are unknown. A same-spelled scalar, texture and layer vector need separate lookups. Preserve vector alpha, HDR, negative values and zero.

**Parent remapping rule.** `tools/lib/textures/resolve_material_texture_bindings.py::remap_parameter`, UE `MaterialInstance.cpp:333,471–499` and `tests/test_resolve_material_texture_bindings.py`.

```text
for level from query toward base:
    examine valid overrides of this kind and exact current key
    if a usable override exists: return value and defining level
    if global: continue
    b = 1 for blend, 0 for layer
    j = index + b
    if parent remap unavailable: unknown
    if j outside decoded table or remap[j] == -1: stop inheritance
    if remap[j] < b: invalid
    index = remap[j] - b
resolve the applicable default for this lookup
```

A missing mapping and a decoded stop have different meanings. Static switches and RGBA component masks use `bOverride`. False is a real override when enabled. A static layer stack can change slot correspondence. Preserve layer order and blends, including a locally overridden stack. The raw snapshot marks some layer values and root defaults omitted. It cannot establish the full stack. Static choices can remove whole code paths. Numeric values alone cannot reverse those decisions.

**Scope and observations.** Blend mode, two-sidedness and opacity-mask cutoff have separate override flags. Ignore inert fields in the serialized override struct. The pinned reader did not expose an equivalent shading-model override flag here. Root values may be defaults. `docs/research/material-fidelity.md` “Inherited mask cutoffs” and “Cooked blend-mode inheritance”, `L/inherited-mask-cutoff-audit.json` and `L/inherited-blend-mode-audit.json` report 288 matching masked records and 5,802 fully attributed mode matches in their respective comparisons. Ascent record 193's `0.333` rounds to `0.3330000042915344` as binary32. A separate 151 source uses covering 413,465 triangles declared Masked but appeared Opaque after conversion. Recover the discard expression separately to calculate the masked coverage. Check opacity expression, cutoff, dither, depth and blend state independently.

### Defaults, expressions and referenced objects

**Source reference.** `MaterialInstance.cpp:986–1012,1790–1812` and `MaterialUniformExpressions.cpp:122–145,352,698–730` under `RT/Engine/Private/Materials/`. `tools/lib/textures/resolve_material_texture_bindings.py` functions `_cached_default`, `_overrides`, `select_reference_table` and `_render_binding` model two distinct questions.

- A game-thread enumeration may obtain defaults from the first effective cached expression data and then apply overrides. Cache presence stops a search for another default table even when a particular key is absent.
- At rendering, a named expression queries the material proxy for a typed value. Check valid instance overrides and parent remaps, including possible font-page substitutions. An unnamed expression, absent proxy or failed lookup uses the selected material's indexed texture. A runtime override may be absent from cooked observations.
- The resource owner's effective referenced-texture array may be inherited from the nearest cache. The observed model falls back to the base for an empty effective array. Preserve order, repeats and nulls. A negative or out-of-range index or wrong UObject type cannot supply a valid indexed value. Missing table data is unknown. Virtual and sparse-volume objects have distinct typed lookups.
- `X/MaterialUniformProbe.cs::ReadTextureGroups/ReadMap` labels Standard2D, Cube, Array2D, ArrayCube, Volume, Virtual and SparseVolume. For each occurrence retain group, ordinal, parameter identity, signed TextureIndex, SamplerSource and VirtualTextureLayerIndex. Repeated expressions can use one object with different samplers. An expression ordinal, referenced-texture index, uniform-buffer resource index and GPU register are four independent coordinates.

**Resource selection (UE model and target observations).** A child with no static permutation can use an ancestor's compiled resource while supplying its own values. Check the first static owner before searching its platform and feature-level resources. If the selected owner lacks an interpretable resource, report it rather than substituting a resource from a different owner. Under the stock model request exact quality first and then a generic `Num` resource where applicable. Keep requested and returned quality distinct. `Num` is not a measured quality setting. `docs/research/material-fidelity.md` “Modeled inherited resources” and `tools/commands/reports/assess_shader_inheritance.py` report 1,765 of 1,769 ancestor candidates for SM6 Low, 171 via fallback. One static child and three spelling exceptions remained. See also the inherited Low evidence checks in `419dd09` and `4cc81b7`. These counts describe resource association.

**Cached parameter tables.** `X/CookedTextureEvidence.cs::ReadCachedDefaults/ReadSoftReference/ReadFontOverrides` examines fixed-array RuntimeEntries at 3, 5 and 6 for TextureValues, RuntimeVirtualTextureValues and SparseVolumeTextureValues. Pair each entry's ParameterInfoSet with its parallel soft-object values only when cardinality and identity are known. An unreadable cache is distinct from a missing one. A font and page need resolution to a texture before substitution.

**Examples of distinct material bindings.** `L/19r8-texture-resolver-fixtures/{README.md,expected.json,slices/}`. BasaltB Low's Diffuse A and B both serialize TextureIndex 1 yet resolve to different overrides. BasaltB and SmRocks share Low resource `47B1DB399A2B6E11EA23583CC60317689B117B86` and 16 pixel memberships over eight digests, including output `0967C2BF635D59C0F99A0592BC582D972E6FAB71`. Their owners, cooked map identities and textures differ. Split Graffiti has three full-identity overrides but one used Diffuse expression, owner package in chunk 10 versus archive in chunk 0. A reported `ParentLayerIndexRemap` property alone did not supply usable remap entries. The older partial-name rows cannot establish this binding.

### CPU uniform expressions and preshaders

**Source reference.** The selected `FMaterialShaderMapContent.MaterialCompilationOutput.UniformExpressionSet` contains numeric parameter metadata, default bytes, texture expressions, preshader programs and the uniform layout. `X/MaterialUniformProbe.cs::ReadMap` checks the 5.1-style headers and flags older split scalar/vector arrays, Preshader2, pre-fixup data, external textures, collections, VT stacks and compact/alternative evaluation metadata outside that bounded interpretation. Distinguish unsupported metadata from genuine empty arrays.

| Field | Units and validation |
| --- | --- |
| Numeric index | Select typed parameter and complete identity. DefaultValueOffset addresses **bytes** of the default blob. |
| OpcodeOffset, OpcodeSize | Byte slice in program data. Check bounds before decoding. |
| FieldIndex, NumFields | Contiguous result-field range. Each field carries type, ComponentIndex and BufferOffset. |
| PreshaderBufferSize | Count of float4 vectors in the studied layouts, hence 16 bytes each. |
| Float field | BufferOffset counts 32-bit components. Destination byte is `4*BufferOffset`. Use ComponentIndex to select the result subrange. |
| Non-float | UE `MaterialUniformExpressions.cpp:854–969` has separate paths including packed bool bit offsets and wider values. The float calculation does not apply uniformly. |

**Recovered instruction subset** from `tools/commands/materials/evaluate_material_preshaders.py::decode_scalar_program/run_scalar_program/evaluate`, `30117a4`, `f9349c6`, `a4181c5`, `08029ae` and `tests/test_evaluate_material_preshaders.py`. Hex below applies to these captured programs.

| Bytes | Stack semantics |
| --- | --- |
| `03 lo hi` | Load little-endian u16 numeric index, resolve exact query override or eligible typed uniform default. |
| `02 01 f32le` | Push literal Float1. |
| `05`, `06` | Pop right then left. Push left minus right, or product. |
| `19` | Saturate top scalar to [0,1]. |
| `24 n x y z w` | Swizzle by lane. Observed single lane followed by three FF bytes, or `03 00 01 02 FF` for RGB. |
| `25` | Append left then right components. Two scalar parameters produce Float2. Another literal 1 and append can form Float3. |

Validate operand widths, stack depth, terminal value, destination width, field count and non-overlap. Round scalar operations to the witnessed precision. Do not silently zero nonfinite or unsupported values. A complete float store can supply a particular shader read even if unrelated headers remain unknown. Reject possible aliasing by unresolved stores. For a float `cbufferLoadLegacy` at register r, lane c, seek exactly one covering store at byte `16r+4c` **after** identifying the buffer. Dynamic addressing needs range evidence.

**TreeBark byte-level example.** `L/19r8-next-direct/uniforms.json` (receipt `91aa671248fbb38950f00360af0dbbb4258a1463`), `TreeBark_M1_Striation_MI` Low SM6 resource 0. Eleven vectors, 108 opcode bytes. Header 0 spans [0,3), `03 00 00`, Float4 at component 0. Header 1 spans [3,12), `03 00 00 24 01 03 FF FF FF`, vector 0 alpha to Float1 at component 4 (byte 16). Numeric 1 is global DiffuseColor default (1,1,1,1) at default byte 16. Same number, different address spaces. The bounded study in `docs/research/material-fidelity.md` “Classify a traced diffuse operation” resolved 4,530/6,076 stores across 287 resources. That evaluator did not solve general non-global inheritance or the full UE VM.

**Additional preshader operations.** The CPU opcode enum in `RT/Engine/Public/Shader/Preshader.h::EPreshaderOpcode` also includes jumps, comparisons, struct field access, texture/texel sizes and virtual texture queries. Consequently even a correct scalar stack interpreter cannot evaluate every material from constants alone. Keep those CPU dependencies separate from the GPU instruction streams below.

### General preshader evaluation and storage

Stock UE 5.3.2 supplies the instruction definitions in `RT/Engine/Public/Shader/Preshader.h`, the operand readers and dispatch in `RT/Engine/Private/Shader/Preshader.cpp:284–953` and numeric operations in `Shader/ShaderValue.cpp`. Preserve the program and associated tables in extraction. Execute in material. The earlier scalar examples are a useful subset of these rules.

| Instruction family | Operand and evaluation rules |
| --- | --- |
| ConstantZero, Constant, Parameter | A typed zero or packed constant begins with value type. Struct adds a u16 index into the struct type table, which selects the flattened component types. Read each component at its own width. Parameter takes a u16 numeric index. Resolve override and typed default via the selected expression set. |
| GetField, SetField | GetField pops a struct and reads field type and i32 component index. SetField pops the new value, reads i32 start and count, and updates the remaining struct. Splat a scalar, otherwise truncate or zero-fill the destination range. |
| PushValue, Assign | PushValue duplicates a typed stack value at u16 depth. Assign replaces the previous value with the top value. Preserve value semantics across stack growth. |
| Math and comparisons | Use the dispatched UE typed operations for addition, subtraction, multiplication, division, fmod, comparisons, min/max, clamp, dot/cross, negation, sqrt/reciprocal, length/normalize, trig, abs, saturate, rounding, sign, fractional, log and exponential families. Preserve operand order, scalar expansion, conversions and result width. Check distinct Frac and Fractional operations against ShaderValue. |
| Swizzle, append and flow | ComponentSwizzle reads count and four lane selectors, with out-of-range components zeroed in the vector path. Append concatenates according to UE type rules. Jump and JumpIfFalse read a signed i32 displacement relative to the cursor **after** that operand. The latter pops a scalar condition. Bound destinations and evaluation steps. |
| TextureSize, TexelSize | Hashed parameter info is a u16 name-table index, i32 parameter index and byte association, followed by i32 TextureIndex. Query effective resource dimensions or reciprocals. A zero depth yields zero reciprocal depth for an ordinary 2D texture. Distinguish known null from missing runtime dimensions. |
| External, runtime VT and sparse uniforms | External scale/rotation and offset read name, GUID and texture index and depend on the external registry. VT and sparse queries use parameter info, texture index and vector index. Keep unavailable runtime dependencies explicit. |

Each header starts with a reset stack. Interpret just its opcode span and scatter the typed result using `MaterialUniformExpressions.cpp:854–979`. The single float-vector fast path copies the common leading width and zeroes excess destination lanes. The general path selects starting ComponentIndex, converts to the field type and stores float/int lanes at 32-bit offsets. Bool offsets count bits. Group by word `offset/32`, shift by `offset%32`, initialize the first group at bit zero and combine subsequent masks without crossing words. Double fields use FLargeWorldRenderScalar and write **all tile floats then all offset floats**. The base is the preshader region, which can follow VT constants. Only the instructions and storage types reached by actual inputs need implementation initially.

## Lighting and per-placement build data

### Actors, environment and view

**Observed lighting actors.** `docs/research/lighting-extraction.md` (`e75b3a2`), `docs/verification/lighting-extraction.md` (`3752b6a`) and `X/LightingExtractor.cs::AddSun/SunPriority`. All 14 surveyed lighting levels contained directional, sky and exponential-height-fog components. No SkyAtmosphereComponent appeared in those levels. Resolve `PersistentLevel.Actors` and the actor's actual LightComponent. Ascent and Range include an unattached +20°/−130° directional template. Summit has two actual directional actors and Corrode two sky actors. Name ranking is a heuristic. In UE space, direction *toward* the sun is minus rotated +X including level rotation. Convert FColor from sRGB before using it as linear light colour. Recorded intensities are raw properties.

| Control | Cooked observation | Consequence |
| --- | --- | --- |
| Ascent | Sun pitch −38.45°, yaw 331.30°, intensity 7, FFD297 ≈ (1,.6445,.3095) linear. Sky 3, approximately (.896,.947,1). Fog density .2, falloff .705, start 5,500 cm. | Distinguish centimetres and metres. Inventory also counts 102 point, 23 spot, 20 rect lights and 15 portals. Baked lights need not contribute dynamically. |
| Foxtrot | Sun −54°/−314.28°, intensity 9, sky 3, fog .1/.724. | Preserve original rotations and shared sky references. |
| Plummet and Poveglia | Some fog fields absent on Plummet, sun intensity absent on Range. | Resolve missing properties using the applicable class/engine default, not zero. |
| Rook | Sky intensities 5 and .1, fog .008/.15. | Resolve active scene and component before choosing an environment. |

**Scope and observations.** Later component references qualify the negative evidence in `docs/research/skybox-assets.md`. AscentSkyMixSmall_CubeMap at 32² and Foxtrot's AscentSky_CubeMap at 512² are PF_FloatRGBA references. They do not prove face orientation, lower hemisphere, convolution, chosen reflection capture or final sampled radiance. `RT/Engine/Classes/Engine/MapBuildDataRegistry.h:48,98–159,183–217,341–345` distinguishes reflection data by GUID (cubemap size, average brightness, full/encoded HDR), light shadow channel/static depth data and mesh shadow maps. Contact shadows and dynamic reflection state require separate observations.

**View-dependent settings.** Nine surveyed unbound post-process volumes report min=max exposure brightness 1, seven WhiteTemp 1500. Split reports FilmContrast .1 and BloomIntensity 1.25. Check override bits, priority, spatial blend, camera settings, exposure history, pre-exposure and tonemapping. The serialized brightness bounds do not justify a unit scene multiplier. Fog density and falloff need altitude, camera distance, inscattering and pass state. A fog-like interpolant alone cannot identify the active actor.

### Registry joins, lightmap coordinates and atlas data

**Observed.** `X/LightmapProbe.cs::Run/ExportAtlases` (`1eb1ee4`, `234e5bb`), `L/19r11-evidence/{census.py,registry-linked.jsonl,resource-coverage.json}`. Follow component `LODData[lod].MapBuildDataId` to the correct level's `<level>_BuiltData` UMapBuildDataRegistry.MeshBuildData entry. Read FLightMap2D type, light GUIDs, CoordinateScale/Bias, ScaleVectors/AddVectors and independent references to HQ, LQ, sky occlusion, AO material mask and virtual textures. Mesh ShadowMap is separate. Keep package index conventions explicit. Different placements of one mesh can have distinct mappings.

- Ascent_Art_A had 206/207 components with a LOD0 GUID, all 206 found, 231 registry entries all LMT_2D, one precomputed light volume and zero volumetric-lightmap volumes. Triad_Art_A matched 422/422. Presence of a registry entry does not guarantee every texture role.
- Ascent_Art_A `5FE5336541D5BE5096CDC4BA1D8EECF8` links AOMaterialMask0_14 (1024×512) and HQ_Lightmap0_14 (1024², 11 mips). Rook_Art_AtkPathB `9D362809419F63853F30B08A474EF167` has HQ_Lightmap0_119 only, with null LQ, sky, AO, VT and no separate shadow (`L/19r9-roof-lightmap/roof-lightmap.json`).
- Duality_Art_DefPathB, Tech_0_FrameWorkA_1/StaticMeshComponent0, GUID `85B5BFE5441C674DAA72699EFFB4F2B0`, 978 triangles, links HQ_Lightmap0_113, AOMaterialMask0_113 and ShadowMapTexture2D_0. Preserve all three independent texture references.

**Observed lower bounds** on 105,649 visual surfaces and 38,256,920 triangles. The census restricts LOD0 and excludes ambiguous joins and instanced/foliage cases. Rows overlap.

| Registry reference | Surfaces | Triangles | Resources |
| --- | ---: | ---: | ---: |
| Material AO | 13,128 | 5,528,176 | 911 |
| HQ | 17,070 | 7,279,591 | 1,227 |
| Shadow | 5 | 1,750 | 1 |

`L/material-hq-atlas-verification/{verify.json,atlases/manifest.json}` reports 2,138 matched records, 2,110 unique files, no decoded RGBA differences. All masks were non-sRGB BC4 and HQ non-sRGB DXT5. All HQ images contained nonopaque alpha. Compare decoded payloads independently of filenames. `R/bake-placements.csv` and `R/Report.md:83–94` count LightMapCoordinateIndex 1 on 15,985 surfaces, 2 on 753, 3 on 25 and absent on 307. This supersedes generalizing from one missing property. Resolve a missing channel using the applicable class/engine default. Do not manufacture UV1 or substitute UV0.

**Source reference.** `US/LocalVertexFactory.ush:1049–1078` and `US/LocalVertexFactoryCommon.ush:108–109`. Form `q = UV[channel] * CoordinateScale + CoordinateBias` componentwise. Check the instance-specific bias replacement and separate shadow bias. For the conventional non-VT two-half layout sample H0 at `(q.x,q.y/2)` and H1 at `(q.x,q.y/2+0.5)`. AO uses the unhalved coordinate. Check the paired vertex shader before assigning a TEXCOORD semantic.

### UE lightmap decoding equations

**UE reference equations.** `US/LightmapCommon.ush::GetLightMapColorHQ/GetLightMapColorLQ` and lines 132–224. Let S and A be scale and add vectors, N the world normal. For HQ, multiplication and squaring are componentwise.

```text
logL = (H0.a + (H1.a−0.5)/255) * S0.a + A0.a
C = H0.rgb² * S0.rgb + A0.rgb
SH = H1 * S1 + A1
D = max(0, dot(SH, (N.yzx,1))) if directional else 0.6
diffuseLighting = C * (exp2(logL) − 0.01858136) * D
```

Stock LQ uses `logRGB=H0.rgb*S0.rgb+A0.rgb`, `l=Luminance(logRGB)` and `logRGB*(exp2(16*l−8)−0.00390625)*D/max(0.00001,l)`. Check backface/subsurface branches separately. Material AO is sampled red squared. Sky occlusion decodes as `(2*rgb−1,a²)`. The VT path uses layers 0/1 for lightmap coefficients, 3 for sky and 4 for AO. Select the matching compiled lighting path; a target shader may omit or modify parts of these stock equations.

## Shader libraries and identification

### Package store and archive v1

**Observed little-endian profile.** `X/ShaderMapProbe.cs::ReadContainer/ReadPackageHashes/ReadArchive/ReadMemberships` and `X/ShaderMapProbe.Extraction.cs::Extract/ReadEntry/FindDxbc`. Read the unique IoStore ContainerHeader chunk. Its `0x496F436E` magic and v3 NoExportInfo profile are separate from the UTOC version.

```text
n = i32(+16)
ids = n u64 values starting at +20
B = 24 + 8*n
end = B + i32(B−4)
i = unique position of package ID in ids
V = B + 16*i + 8
count = i32(V)
if count == 0: empty reference set
start = V + i32(V+4)
require count > 0 and B+16*n <= start and start+20*count <= end <= payload length
read count consecutive 20-byte map hashes
```

The displacement is relative to the **view**. Check counts and arithmetic before allocating. A package can reference several maps or include several exports. These hashes alone cannot assign resources to each object.

Archive header i32 version 1 is followed by these arrays, each prefixed by its own i32 element count.

| Order | Entry bytes | Contents |
| ---: | ---: | --- |
| 1 | 20 | Map resource hashes |
| 2 | 20 | Shader output hashes |
| 3 | 12 | Group IoStore chunk IDs |
| 4 | 8 | Per map, u32 first index and count into array 7 |
| 5 | 8 | Per shader, u64 frequency bits 0–3, group 4–33, uncompressed byte offset 34–63 |
| 6 | 16 | Per group, u32 first index, count, unpacked size, packed size |
| 7 | 4 | Shared u32 shader-table indices, sliced by maps and groups |

Validate parallel counts, group/chunk references and every index slice. Preserve the exact ordered map slice including duplicates. An ordinal in that slice is distinct from a global shader-table index. A group contains byte ranges for multiple shaders.

```text
j = indices[map.first + resourceOrdinal]
(stage,g,begin) = unpack(shader[j])
members = indices[group[g].first : group[g].first + group[g].count]
require j in members and all referenced entries identify g
packed = resolve(groupChunk[g], owning container then other mounted containers)
require len(packed) == packedSize
raw = packed if packedSize == unpackedSize else OodleDecode(packed,unpackedSize)
end = least offset greater than begin among members, else unpackedSize
require len(raw) == unpackedSize and 0 <= begin < end <= len(raw)
wrappedShader = raw[begin:end]
```

**Resource hash and membership invariant.** `RT/RenderCore/Private/ShaderResource.cpp::FShaderMapResourceCode::Finalize` and `tools/lib/shaders/model_ue_base_pass_shader_lookup.py::join_cooked_shaders`. SHA-1 of the concatenated raw 20-byte output hashes in resource order equals the resource hash. Compare stage as well as hash across same-platform copies. A frozen row's resource index selects this sequence. Compare its frequency and the little-endian first four output-hash bytes to its sort key. The cooked map ID hash, shader output hash, DXBC container hash field and independently computed SHA-256 of wrapped or sliced bytes are **different** identities.

**Archive reconstruction observations.** [retoc shader library reconstruction at 885a8dae](https://github.com/trumank/retoc/blob/885a8dae740cb1ce1e41ff2e74f67f9f0c118237/retoc/src/shader_library.rs), `82edd67`, `fa311f2`, `docs/research/material-fidelity.md` “Stable shader keys” and “Candidate shader associations”. Package-store map references plus serialized package names permitted recovery without loose ShaderAssetInfo. Chunk2 yielded 116 maps, 897 shaders, 16,529 associations and 6,176 packages. All three StoneBrickWall SM6 maps matched 19 members each. Across 14 SM6 libraries 2,435/4,229 paths had direct associations. Eleven further case differences needed exact export and set checks. When resolving a member across archives, use the owning resource's ordered membership, platform, frequency and bytecode identity; a matching hash without the resource relationship is insufficient.

### Frozen shader maps

**Observed SM6 frozen-image profile.** `X/FrozenMaterialShaderMembership.cs` (`d218fef`, `1dbaebd`), `tests/extraction/frozen-material-membership/Program.cs`, `tests/test_cooked_shader_membership.py`. Keep the original frozen bytes, name patches, type dependencies and pointer tables together. Typed decoding can lose the distinction between null and indexed slot zero. The validated profile uses 64-bit pointers, maximum field alignment 8, Initialized and AlignBases. Revalidate layouts after any cook change.

| Encoding | Decode and reject conditions |
| --- | --- |
| Relative pointer p at byte o | Zero only if nullable. Otherwise require bit 0 set. Target `o + (signed64(p) >> 24)` using arithmetic shift. Check in-image span and four-byte alignment. |
| Dependency | `((p >> 1) & 0x7fffff) − 1`. Plain targets require −1. Derived shaders require a valid image-local type dependency. |
| Indexed pointer | Zero means null. Odd `2*i+1` selects slot i from the appropriate type or vertex-factory table. Reject even nonzero and out-of-range values. |
| Frozen array | u64 relative pointer, i32 Num, i32 Max. In this profile Num=Max≥0, empty pointer zero. Bound the full count × stride. |

At root offset zero and each mesh shader map, offsets relative to the map start are as follows.

| Offset | Value |
| ---: | --- |
| +24, +40, +56 | Parallel arrays of u64 shader type hashes, i32 permutation IDs and pointers to derived shaders. Require equal lengths. |
| +72 | Pipeline pointer array. Each pipeline begins with u64 type hash, five nullable shader pointers and five i32 permutation IDs. Validate occupied slots against stage. |
| +88 | Unique platform name patch for PCD3D_SM6. ScriptName spans 12 bytes or MinimalName 8, followed by eight skipped bytes in this profile. |
| After patch and skipped bytes | Root has a mesh-map pointer array. Mesh map has the u64 vertex-factory hash. |

At the derived shader target, read indexed type at +192 and nullable indexed vertex factory at +200. At +208 read u32 target with stage in low four bits and platform in next 16. At +212 read i32 resource index, at +220 u32 sort key. Require type, VF, platform, stage, ordinal and sort key to agree with typed data and surrounding rows. Keep pipeline type where present. Verify the saved layout size **and** hash, e.g. type `0437E0BB996F1E5C` uses 382 and `2AD257A97F1F9B69F3B7ACE9E9953B95C1986FF6`. A dependency index is local to its image. Use the combination of type and layout metadata rather than matching size alone.

**StoneBrickWall membership example.** `L/19r9-frozen/review-uniforms.json` and `review-archive.json`, `StoneBrickWall_B_M0_MI`. Three SM5 and three SM6 resources. Each SM6 resource has 30 rows against 19 ordered outputs. First standalone row has VF `391C2B78C893A52A`, type `0437E0BB996F1E5C`, permutation 0, stage 3 (pixel).

| Quality | SM6 resource hash | First row ordinal |
| --- | --- | ---: |
| Low | `49C2FCE8E6A73E7214801F9D5ABA34FAB954C964` | 16 |
| Medium | `D43A3ABA94CF4B3532BE900F337EE5D9C8528427` | 17 |
| Num | `0DF5875D8CA7B81C83E520B60FD716BC5748BE70` | 10 |

Low's first sort key is 617226399. TreeBark above shares this Low resource hash. Caching evaluated instance values solely by shader hash can therefore bind the wrong material.

**Additional frozen-layout observations.** `R/Report.md:75`, `R/shader-layouts.csv` and `R/checks/validate-layouts.py` describe 5,352 initial successes and 1,119 further uses across 694 owner/hash jobs with 46 additional layout tuples. The isolated comparison reported pixel rows for all 6,471 selected uses. Commit `1dbaebd` records matching layout tuples. These observations address decoding layouts, rather than complete shader analysis.

### Permutations and actual selection

**Source reference.** `RT/Renderer/Private/BasePassRendering.cpp:121–175,512–613`, `RT/Engine/Private/Materials/MaterialShared.cpp:3297–3407`, `RT/RenderCore/Private/ShaderMap.cpp:303–323`, `RT/RenderCore/Public/ShaderPermutation.h` and `tools/lib/shaders/model_ue_{base_pass_shader_lookup,shader_permutation_domain}.py`. The conventional default-GBuffer case selects a mesh map by VF, then registered vertex and pixel types and permutation. Type names encode lightmap policy and pixel skylight variant. No-lightmap, volumetric, cached volume/point, LQ, HQ and distance-field shadow plus HQ policies are distinct. A 128-bit output special case exists. Permutation 0 in the ordinary model does not imply one universal shader.

For dimensions of sizes n0,n1,…, a mixed-radix ID is `d0+n0*(d1+n1*(…))`. Decode by remainder then integer division. Contiguous dimensions subtract their start. Stock sparse dimensions can number values in reverse declaration order. Recover the exact domain and type registration before assigning labels. A numeric ID does not disclose game-specific defines. Use the registration/name hashing rules to identify the captured VF/type rows.

**Runtime-dependent selection.** Narrow by quality, feature level, actual LOD/VF, pass, lightmap and shadow policy, material mode, interpolation requirements, stage compatibility and available resources. Use the compatible compiled variants for static analysis; retain ambiguity if the available placement and configuration do not select a unique variant. Exact native-frame selection additionally depends on runtime state.

**Practical selection for a conventional base pass.** `RT/Renderer/Private/BasePassRendering.cpp:2085–2160` supplies the policy tests. Start with the placed section, effective instance and first static owner for the requested platform, feature and quality. Identify the applicable pass, LOD and vertex-factory path before filtering rows.

1. A texture lightmap interaction requires static lighting, an applicable mesh light-cache interface and a lit material. HQ requires platform and interaction support. Select the combined distance-field-shadow/HQ policy for a texture shadow interaction, otherwise ordinary HQ. If HQ is unavailable use supported LQ or no lightmap. A registry atlas alone cannot select the policy. Without texture lighting consider volumetric or cached indirect paths for eligible primitives, accounting for mobility and scene data.
2. Use the skylight setting, output layout and registered type/domain to select stage rows. `RT/Core/Private/Serialization/MemoryImage.cpp:1149–1214` implements FHashedName. For non-None names uppercase the **comparison entry**, encode as ASCII or UE uppercased wide text converted to UTF-8, then CityHash64WithSeed over the bytes excluding terminator, seeded with the internal FName number. None hashes to zero. This differs from package ID hashing. Use registered spellings (`RT/RenderCore/Private/Shader.cpp:254,942`) and retain unknown game-specific hashes. The internal shader lookup bucket is not the full type hash.
3. Keep pipeline rows separate from standalone shaders. Compare the paired signatures, vertex declaration and resource requirements. Match semantic, semantic index, component coverage, type and register location. Check interpolation qualifiers and rasterizer-provided values. Trace the producer through manual fetch, instance data and swizzles. A PS TEXCOORD4 may carry transformed mesh UV1.
4. Use the compatible source-derived selection when its inputs are available. If several candidates give the same requested computation with the same bindings, that attribute can be resolved without picking a unique draw. Preserve alternatives where the difference matters.

### Pipeline state cache

**Pipeline cache inventory.** No named `.shk` or `.scl.csv` in the surveyed manifest/mounted index. `ShooterGame/Content/PipelineCaches/Windows/ShooterGame_PCD3D_SM6.stable.upipelinecache` in chunk 0 PAK is a pipeline cache. `L/stable-shader-keys.S1bIlM/pipeline-cache-report.json`, `tools/diagnostics/shaders/inspect_shader_pipeline_cache.py::inspect_cache/graphics_state`, `2671c0a` and `tests/test_inspect_shader_pipeline_cache.py` document v25, game 6022148, platform 49, TOC offset 267129, order 2, 664 graphics and three compute entries.

For extraction, start with the [stock pipeline cache reader and its limits](interop.md#where-additional-binary-work-is-justified). Use the layout below to check the projection and recover omitted fields.

**Observed binary layout.** Little-endian packed notation, B=u8, H=u16, I=u32, Q=u64, i=i32, f=f32, x=skipped byte. Check the profile against `RT/RHI/Private/PipelineFileCache.cpp` and `RT/RHI/Public/RHI.h`.

- Header `QIIB16sQQ` contains magic `0x5049504543414348`, version, game, platform, GUID, TOC offset and final u64. TOC magic `0x544F435354415232`, u8 common-GUID flag with optional 16 bytes, u32 order and count. Each row `IQQ16x36xi` gives key, offset, size and hash count, followed by 20-byte hashes and 18 trailing bytes. Check EOF `0x454F462D4D41524B`, non-overlapping spans and equality of descriptor and TOC hash sets.
- u32 kind 0 carries a compute hash. Kind 1 stores VS, PS, GS, MS, AS hashes, zero for absent. Frozen graphics slot order is VS, MS, AS, PS, GS. Do not zip these orders.
- Graphics has i32 vertex count, `BBBBHH` per element (stream, byte offset, type, attribute, stride, instance flag), eight 7-byte colour/alpha blend tuples including write mask, independent blend and alpha-to-coverage. Archive bool is u32. Raster fields `ffBBB` plus two bools precede depth write/test, front and back stencil state and read/write masks.
- Eight `IQBB` target records precede `IIIIQ` active count, samples, primitive, depth format and flags, seven single-byte attachment/subpass fields and a fragment-density bool. Require exact descriptor consumption.

**Pipeline cache examples.** Four PSOs match three StoneBrickWall Num pixel hashes. Keys 2635452232 and 3465516236 use VS `2353e9a0d9b4ba9c497f3e98db28af998983ae11` and PS `fdf9beceb83de98a70b0bc685f41ed55f143630a` with opposite culling. All four use One/Zero Add, RGBA writes and no alpha-to-coverage. Surviving pixels replace destination colour even though output alpha is zero. One variant also conditionally discards using screen-space dither and COLOR1.z. `L/19r8-pso-variant-coverage/{README.md,results.json}` (`a957abb`) found same-resource VS/PS pairs for just 7/1,530 inherited pixel memberships across 244 groups, six keys covering 23/2,962 uses. Cache absence is not grounds for rejecting an otherwise compatible variant.

### Instanced-mesh shader pairing example

**Placed instanced-mesh example.** `L/19r8-stonebrick-native-eligibility/{README.md,cooked.json,comparison.json}` at `016c70a`. Ascent_Art_A export 202, `PersistentLevel.AScaffold_3_ConcreteWallB_5.InstancedStaticMesh`, has five instances. The first translation matches after applying the component transform and comparison basis. The only conventional LOD has 12 positions, low-precision tangents, two half-precision UV sets and one six-triangle section starting at index 0, vertices 0–11. Component slot 0 replaces Concrete with StoneBrickWall_B_M0_MI. Neither the mesh nor component LOD supplies authored vertex colour. The actual default SRV remains unknown.

| PSO key in hex | Stage-pair discriminator |
| --- | --- |
| `9d15cf48` and `ce8f94cc` | ATTRIBUTE0 float3, SV_VertexID, LocalVF manual UV/tangent/colour reads, TEXCOORD4 and PrecomputedLightingBuffer present. |
| `5b762aa1` | VS `2a93ac4a…`, PS `6b1e69cc…`. Float3 expanded with w=1. SV_InstanceID and SV_VertexID, InstanceVF origin, transform and lightmap fetches. Declaration has instance attributes 8–12 absent from VS inputs. COLOR1.z affects discard. |
| `3838a139` | VS `15d65fcf…`, PS `47e68457…`. LocalVF without TEXCOORD4 or PrecomputedLightingBuffer. |

In each pair PS inputs matched VS semantic, index, register, format and used components, allowing rasterizer system values such as SV_IsFrontFace. A position-only declaration can still fetch many attributes by SRV. The second case is the instancing-compatible candidate; use the actual placement inputs when determining lightmap and stream bindings.

## GPU code and computational tracing

### D3D12 wrapper before disassembly

**Observed writer profile.** `tools/diagnostics/shaders/inspect_d3d12_shader_wrapper.py::_tokens/_optional/inspect_wrapper`, `tests/test_inspect_d3d12_shader_wrapper.py`, UE `ShaderCore.h` (FShaderResourceTable, FShaderCodeReader), `ShaderCompilerCommon.cpp::BuildResourceTableTokenStream` and `D3DShaderCompilerDXC.cpp` graphics PostSRTWriterCallback. A DXBC magic scan is a discovery hint. The two measured complete graphics members permit stronger framing.

1. Read u32 ResourceTableBits, then five counted u32 arrays in order SRV, sampler, UAV, layout hashes, texture. DXBC begins immediately after these arrays in this profile.
2. `codeEnd = memberSize − trailingU32`. Optional size includes its four-byte footer. Between codeEnd and the footer each record has u8 key, u32 length, payload. Key `p` contains five bytes for flags, samplers, SRVs, CBVs, UAVs. Key `u` contains counted FString buffer names. Check ranges, duplicate keys and name coverage.
3. In each nonempty token stream the first `bit_length(ResourceTableBits)` words are word indices to each slot's first token or zero. Require sorted tokens and `0xffffffff` termination. Slot = high 8 bits, resource index = next 16, bind index = low 8. Resolve the slot's layout hash and name. Texture, SRV and sampler streams have different meanings.
4. Require DXBC size to reach codeEnd and a valid stage. Contiguous part coverage was checked for these two members. Different writer callbacks or padding need separate evidence.

**Wrapper framing examples.** `L/19r8-wrapper-samples/*.member.bin` and `*.inspection.json`.

| Output hash prefix | Bytes | Bits / offset words / layout hashes | DXBC half-open span |
| --- | ---: | --- | --- |
| `03782AC1DE18F2ED` | 38,963 | 2 / 2 / 4 | [96,38872) |
| `1615ACEF7A76E5A6` | 39,243 | 24 / 5 / 5 | [192,39120) |

The first disproves using the layout-array length as the token header width.

### DXBC container and DXIL representation

**Source reference.** [LLVM DirectX container description](https://llvm.org/docs/DirectX/DXContainer.html), [Microsoft DXIL specification](https://github.com/microsoft/DirectXShaderCompiler/blob/main/docs/DXIL.rst), `tools/commands/shaders/survey_shader_bytecode.py::parse_container` and `tests/test_survey_shader_bytecode.py`. DXBC denotes the enclosing container, including for SM6 DXIL. Older SHDR/SHEX instruction streams require a different decoder.

| Offset | Contents |
| --- | --- |
| +0, +4, +20 | DXBC, 16-byte digest field, two u16 version fields |
| +24, +28, +32 | u32 total length, u32 part count, part offsets relative to container start |
| Each part | FourCC, u32 payload size, bounded payload. Reject overlap and offsets into the header. |
| DXIL payload P | u32 program version/stage, u32 word count, DXIL magic, version, bitcode offset and byte count. Stage = program >> 16. Bitcode begins at `P+8+offset` relative to the embedded bitcode header. |

Check LLVM bitcode bounds and the signature and validation parts actually present. ISG1/OSG1 describe signatures, PSV0 pipeline validation, RDAT runtime data when present. Stripped reflection changes what can be named. A DXIL module uses LLVM-based typed SSA plus shader-specific intrinsics and metadata. Retain stage/profile, entry point, semantic index, component mask, interpolation, system values, register space, class, range and dimension. A signature element ID is not a mesh UV number.

**Disassembly and translation observations.** `docs/research/material-fidelity.md` “Shader dependency coverage”, `L/stonebrick-shader-survey.json`, `d52ce85`, `5af12d1`. One sample had 48 files and 30 distinct SM6.6 pixel shaders disassembled by DXC. A separate StoneBrickWall sample yielded 108 SM6 pixel memberships across four aliases but only 27 distinct containers. The retained DXC distribution under `L/tools/dxc` is dated 2025-07-14. `dxc -dumpbin <container> -Fc <listing>` gives the textual evidence used here. [dxil-spirv](https://github.com/HansKristian-Work/dxil-spirv) `a696bb6` and [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) `d8e3e2b` produced validated logical-address SPIR-V, HLSL and reflection for all 27. Physical-address translation failed at HLSL emission for all 27. Translated expressions can help recover dependencies and computation, but the original authored graph is not required for reconstruction.

### Choosing a representation for analysis

**Observed tool roles.** `tools/commands/shaders/{survey_shader_bytecode,translate_dxil_samples,trace_associated_shaders,trace_dxil_dependencies}.py`, `e5bc702`, `4598df5` and `5af12d1` distinguish two computations. DXC disassembled the original DXBC/DXIL bytes, exposing native signature and binding tables plus SSA instructions. The dependency tracer walked definitions in that listing. Separately, dxil-spirv translated DXIL with `--validate --bindless --no-bda`. SPIRV-Cross generated HLSL for shader model 6.6 and reflected the translated module. The latter showed readable arithmetic, shader inputs, resources and use of sampling and discard. It did not assign UE parameter names to sample occurrences.

In `L/stonebrick-shader-survey.json` all 27 programs include createHandleFromBinding, annotateHandle, cbufferLoadLegacy, sampleBias, dot3, loadInput and storeOutput. Twelve include discard, nine sample and seven sampleLevel. These overlapping counts guide initial instruction coverage for this cohort only.

**Verified example of a transformed binding.** Compare `L/stonebrick-shader-survey.json` entry `0687a2a0cb17de19aa15765738719c23ff5fa90a09e7261546e0c76cef2ceee0` with the same stem's `.reflection.json` and `.logical.hlsl` under `L/translated-stonebrick.cBkgYi/`.

| Observation | Native DXC listing summary | Translated representation in this run |
| --- | --- | --- |
| Texture and sampler identity | Material_Texture2D_0 through _2 at t0–t2 and corresponding samplers s0–s2 | One unbounded 2D image array at set 0 binding 0 and sampler array at set 2 binding 0. Three SampleBias calls use different offsets from supplied base indices. |
| Constants | Globals, View and Material at cb0, cb1 and cb2 | BindlessCBV array at set 5 binding 0, with RootConstants push constants. The sample bias still reads vector 160.x through an indexed buffer. |
| Control and I/O | One discard, four storeOutput operations, three sampleBias operations | Fragment inputs and vec4 SV_Target at location 0, samples using TEXCOORD.xy, and generated discard state/helpers carrying a COLOR_1.z condition. |

The old tracer had direct access to original register spaces, handle operands, sample lanes and byte offsets in one listing. That explains the engineering advantage of using it for the UE join. No comparative benchmark or documented rejection of all structured readers was found. The array remap is specific to these options. It does not demonstrate that every translation loses the original binding, or that the translated arithmetic is wrong. Translation can restructure branches, replace intrinsics, rename IDs, alter resource addressing and represent precision/fast-math controls differently. Validation checks target-module validity. It cannot recover discarded names, supply the descriptor remap or establish numerical equivalence.

| Candidate | Practical advantages | Cost and decision rule |
| --- | --- | --- |
| In-memory DXC disassembly | Small initial integration via [IDxcCompiler3::Disassemble and DXC APIs](https://github.com/microsoft/DirectXShaderCompiler/blob/main/include/dxc/dxcapi.h). Native identifiers and instructions are easy to inspect. | Formatting changes, type syntax, phi predecessors and flags enlarge a text parser. Formatting and parsing allocate extra memory. Suitable for diagnostics and a limited subset if a structured reader proves disproportionate. |
| Direct structured DXIL | Use a compatible bitcode reader with [LLVM values, uses and basic blocks](https://llvm.org/docs/ProgrammersManual.html) or DXC's [DxilModule](https://github.com/microsoft/DirectXShaderCompiler/blob/main/include/dxc/DXIL/DxilModule.h). Follow def-use and CFG without constructing text. Preserve native dx.op, types, metadata and resource ranges. | DXIL is a restricted LLVM dialect with a [3.7-era bitcode contract](https://github.com/microsoft/DirectXShaderCompiler/blob/main/docs/DXIL.rst). Test compatibility, metadata retention and build size. Public DXC reflection/disassembly APIs do not supply a general instruction iterator. Building against DXC internals couples versions. |
| Structured SPIR-V | [SPIRV-Tools](https://github.com/KhronosGroup/SPIRV-Tools/blob/main/README.md) provides `spvBinaryParse` callbacks and validation. Its [optimizer IRContext](https://github.com/KhronosGroup/SPIRV-Tools/blob/main/source/opt/ir_context.h) has def-use, CFG and dominator analyses. [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross/blob/main/spirv_cross.hpp) exposes resources, decorations and active variables. | Additional translation and mapping work. Optimizer internals require source/version coupling. Analyses describe the translated program. Keep original DXIL reflection and explicit [dxil-spirv remapping callbacks](https://github.com/HansKristian-Work/dxil-spirv/blob/master/dxil_spirv_c.h) if this path is used. |
| Native analysis with optional comparison | One native representation for computation, DXC for diagnostics or reflection where available. Compare translated expressions only for a concrete question. | Avoid maintaining two tracers. [dxil-spirv's small LLVM subset](https://github.com/HansKristian-Work/dxil-spirv) is worth inspecting for parsing, but its translator internals are not a promised standalone analysis API. |

**Recommendation for milestone 2.** Keep DXIL authoritative. First try a structured reader on a vertex shader, the SmRocks pixel program and a branch/phi case. Require usable signatures, original handle ranges and spaces, ordered operands, flags, block edges and the discard predicate. If a compatible reader adds little integration cost, use its existing graph and build only shader-specific semantics. Otherwise use pinned in-memory DXC text for the necessary subset, explicitly reporting unsupported syntax. Prefer this bounded fallback to a full custom LLVM parser. Compare time and memory on a small existing batch only if cost would change the choice. No production SPIR-V round trip or dual backend is required. **Milestone 1 only needs to preserve the complete member, DXBC span and related metadata.**

### Backward slicing and expression recovery

**Dependency analysis algorithm.** `tools/commands/shaders/trace_dxil_dependencies.py::parse_instruction/trace_sink`, `tools/lib/shaders/trace_material_sample_expressions.py::trace_expressions/join_preshader_lane`, `tests/test_trace_material_sample_expressions.py` and `tests/test_trace_dxil_dependencies.py`.

```text
index definitions by (function, SSA value), preserving instruction and operand order
for each output component, discard predicate or relevant side effect:
    walk reachable definitions from that operand
    track requested lane through extractvalue, vector construction and swizzles
    preserve operation, types, predicates, constants and fast-math flags
    record sample occurrence with coordinates, handles, gradients, offsets and LOD operands
    recurse into those operands too, retaining dependencies on earlier samples
    record input signature reads and buffer byte ranges
    mark unsupported paths and cycles explicitly
```

- Build a DAG with shared subexpressions. Distinguish multiple samples through one handle. Do not count `%dx.types.*` names or branch labels as SSA operands. Track dynamic indices, address dependencies and dependencies of sample coordinates as well as the final texel lanes.
- `loadInput` selects signature ID, row, column and possibly an additional vertex axis. `storeOutput` specifies signature and component. `extractvalue` on a sampled return selects a lane. Preserve status separately. `cbufferLoadLegacy` returns a packed register. Explicit byte-address loads require their own alignment and width.
- `fsub` and division are ordered. Preserve casts, signedness, half versus float, FMA contraction, comparison predicates, saturation and NaN/fast-math assumptions. DXIL Log and Exp in the blend below are base two. A select has both data dependencies and a predicate. A phi requires predecessor-sensitive reasoning. A branch controlling a write or discard may matter without a direct value edge.
- Unresolved memory aliases, atomics, barriers, calls, loop-carried values, wave/quad operations and derivatives limit a simple SSA slice. A budget-truncated deep visit cannot invalidate a later complete shallow visit.
- Recover the **meaning of the boundary**. `tools/lib/shaders/identify_forward_material_boundary.py` recognizes `B−B*M` across three lanes in a stock non-Strata diffuse split (`US/BasePassPixelShader.usf`). This is an unordered structural witness until RGB order, metallic transformations and pass are independently established. Final SV_Target RGB can already include lighting and fog.

## Recovered material computations and binding examples

### General buffer and resource binding

Prefer the decoded initializer from the exact resource. To interpret or reconstruct it, `RT/Engine/Private/Materials/MaterialUniformExpressions.cpp::FUniformExpressionSet::CreateBufferStruct` (352–578) defines this order for the stock profile.

1. The leading region contains two uint4s per VT stack, one uint4 per virtual texture expression and two uint4s per sparse volume texture. Thus the preshader byte base is `16*(2*stacks + virtual + 2*sparse)`. Append the preshader float4 vectors. Convert a legacy float cbuffer read to a preshader-relative offset by subtracting that base only after establishing the Material binding.
2. Append texture/sampler pairs for Standard2D, Cube, Array2D, ArrayCube and Volume groups in order. Sparse volumes have page table, physical A/B, streaming info and sampler. External textures have texture and media sampler. Each VT stack has a page table, another when layers exceed four, and indirection. Follow with virtual physical texture/sampler pairs and shared wrap/clamp samplers. Use shader parameter pointer alignment (eight in the observed profile) and round final size to struct alignment (16 here). A resource index is not generally twice an expression ordinal.
3. `RT/RHI/Public/RHIUniformBufferLayoutInitializer.h::ComputeHash` starts a u32 at `(ConstantBufferSize << 16) OR (BindingFlags << 8) OR hasStaticSlot`. XOR every member offset. Consume member types from the end in groups of four with shifts 0,8,16,24, then a remaining pair with shifts 0,16 and any last type unshifted. Compare ordered offsets and types as well as the hash.
4. For each sample, follow texture and sampler handles independently through annotations, range selection and aliases. For a legacy createHandle resolve class and range ID from DXIL metadata. For createHandleFromBinding preserve class, space, bounds, index and nonuniform flag. Dynamic or heap indices require descriptor context. Use a matching wrapper token stream and bind index only in a compatible register space. Join its buffer slot/name and layout hash to the typed resource member, then to the expression occurrence and the queried child's effective parameter. Shared samplers may bypass the adjacent per-texture sampler.
5. Distinguish root constants, View, Material, primitive and PrecomputedLightingBuffer data by their own reflection and shader bindings. A wrapper uniform-buffer slot is not automatically a CBV register. Preserve non-material reads symbolically when the corresponding view or placement is unavailable.

### Attribute boundaries for material reconstruction

Use `US/MaterialTemplate.ush:2786–2800,2947–3010,3255–3271` and `US/BasePassPixelShader.usf:853–866,1076–1077,1343–1387` as semantic anchors. Compiled code can inline, specialize or eliminate these boundaries.

| Requested value | Where to stop tracing and what can obscure it |
| --- | --- |
| Base colour and metallic | Look upstream of the diffuse/specular split. A product with one minus metallic does not uniquely determine both factors. Recover shared pre-lighting lanes before view overrides and lighting. |
| Roughness | Separate texture factors and saturation from later geometric antialiasing or BRDF remapping. A final highlight cannot determine the input. |
| Normal | Distinguish sampled and unpacked tangent normal, transformed world normal and lighting normal. Check basis, sidedness and normalization. A pre-transformed world normal must not be transformed twice. |
| Emissive | Identify the material's additive HDR contribution before exposure or presentation. An emissive tint alone does not establish its mask or intensity. |
| Opacity and coverage | Separate raw opacity, mask minus clip threshold, conditional discard, dithering and output blend/write state. Layer blend alpha can have no opacity role. |
| AO and baked lighting | Distinguish paint or material AO blending from scalar occlusion and lightmap irradiance. Preserve the actual sampling coordinates, coefficients and lit/unlit branches. |

For layered M_Master_V5, retain stack order, layer/blend association, inherited remaps and compiled switch choices. A missing editor graph need not prevent tracing the compiled operation. For embedded dynamic instances use their full outer chain and distinguish serialized overrides from later changes. Keep font pages, collections, foliage wind/vertex displacement and special shadow or translucent passes separate when reached. Do not extrapolate BaseEnv slot meanings to these families.

### Worked resource binding — Breeze SmRocks

**Recovered binding for the named compiled variant.** `4598df5`, `tools/commands/shaders/resolve_material_shader_layout.py`, `tests/test_resolve_material_shader_layout.py::test_live_smrocks_num_frozen_initializer`, `tests/test_trace_material_sample_expressions.py::test_pinned_smrocks_num_occurrences`. Query `/Game/Environment/Asset/Props/Rock/5/M1/Rock_5_M1_BeachTileASmRocks_MI.Rock_5_M1_BeachTileASmRocks_MI`, parent `BaseEnv_Blend_MAT_V4`. The logical Chunk1 SM6 archive was associated with `pakchunk0-WindowsClient.utoc`. Names alone cannot locate a physical group.

| Identity | Value |
| --- | --- |
| Num SM6 resource | `94243A2C6E9C02E987790A14F52A32C9942E3E63` |
| Cooked map ID | `9A82A1AA5E43738798B395653E2A272079BF12DB` |
| Pixel output | `1615ACEF7A76E5A6E8A9C903DFBF26FA84FC4C0D` |
| Wrapped SHA-256 | `4ef8a38d880f309a52584a5a69d0fd4b7d8276d708de20868026d5e8bdec8fe7` |
| DXBC SHA-256 | `f1712cabdd1e10e39ae28a4608e4aca2486b1add2d43872eaef9ae2fa72e56cd` |
| DXC listing SHA-256 | `b77acce45f917908dd2f5d21bdcd7790d10632092820ec179f463693e495dffb` |

Cross-check `L/19r8-texture-metadata/layout-check/smrocks.json`, `L/19r8-wrapper-samples/proof.json`, the complete member, `L/19r8-alpha-contract/replay.dumps/<DXBC SHA-256>.<listing SHA-256>.ll` and `L/19r8-ranked-proof/SmRocks-Num.alpha-blend.json`. The member and listing digests were checked directly. Slot 3 is Material, hash `0x04780908` (74975496). Seventeen preshader float4s occupy bytes 0–271. The twelve resource offsets are 272 through 360 in steps of eight, types [5,8] repeated five times then [8,8], total size 368. The frozen initializer corroborates `FUniformExpressionSet::CreateBufferStruct` for this case. Texture/sampler pairs precede shared wrap/clamp samplers. Standard2D order is Texture A Normal, Texture B Normal, Diffuse A, Diffuse B, MRA A. A layout hash alone cannot encode these names.

| DXIL space 0 SRV | Handle → annotation → SampleBias | Texture token resource | Expression | Binding source |
| --- | --- | ---: | --- | --- |
| t4 | `%4 → %199 → %201` | 4 | 2, Diffuse A | Instance override |
| t5 | `%3 → %277 → %279` | 6 | 3, Diffuse B | Instance override |

Follow `createHandleFromBinding` class, bounds, space, index and nonuniform flag through `annotateHandle`. Join reflection and typed resource-table token to the buffer layout, ordered expression and effective object. Repeat separately for sampler handles. Here both samples use `%82,%83` with separate bias operands. Low uses ordinals 0/1. Neither ordinal pair can be inferred by subtracting a universal register base.

The dump has nine samples and five sinks. Cube SampleLevel `%432` depends transitively on earlier sample alpha. The narrow proof above identifies only two expression bindings. `%37` loads COLOR0.a, `%205` extracts `%201.a`, `%206` reads register 7 and `%208–217` calculate the guarded power below. The listing also has a discard on `%353` and SV_Target0 writes `(%550,%551,%552,0)`. Analyse the other sinks separately when their outputs are required.

### Material family distribution

**Observed family distribution.** `L/material-fidelity-family-ranking.json` and `docs/research/material-fidelity.md:249–257,315–338`. Of 4,229 paths, 4,215 traced to 386 roots. Fourteen nested Icebox wind-streak dynamic materials accounted for 28 triangles. Geometry is placement weighted. Shared roots can have different static permutations, layered stacks and overrides.

| Terminal root | Source paths | Triangles |
| --- | ---: | ---: |
| BaseEnv_MAT_V4 | 2,494 | 26,919,845 |
| BaseEnv_Blend_MAT_V4 | 525 | 3,165,180 |
| BaseEnv_MAT_V4_ShadowAsTranslucent | 17 | 2,820,040 |
| LayeredEnv M_Master_V5 | 222 | 2,350,568 |
| BasaltEnv_MAT | 1 | 549,219 |
| BaseEnv_MAT_V4_Overlay | 51 | 417,706 |
| BaseEnv_MAT_V4_Foliage | 15 | 335,412 |
| M_RockSalt_Optimized | 1 | 216,628 |

For a bounded BaseEnv Low variant, corresponding Diffuse RGB lanes multiply preshader register 3.xyz (`tools/commands/shaders/classify_dxil_diffuse_multiply.py`). Across the blend family 140 paths met the Use Diffuse B Alpha branch condition in one survey, but only 92 supplied a distinct non-placeholder B binding. Use the compiled expression for each distinct variant; the switch is not a substitute for shader analysis.

### Recovered material operations and examples

**Recovered two-layer variant equations.** In the traced two-layer family, v is the interpolated vertex weight, a the designated diffuse sample's alpha, m and p cooked numeric values. A and B below include applicable layer factors.

```text
x = v + (a*v)*m
w = saturate(x <= 0 ? 0 : exp2(log2(x)*p))
rgb = A.rgb + w*(B.rgb − A.rgb)
```

Use the same sampling occurrence that supplied the evidenced lane. A separate lookup with different derivatives or bias is not interchangeable. Blend weight is independent of final opacity. `tools/commands/shaders/classify_dxil_diffuse_alpha_blend.py`, `tests/test_classify_dxil_diffuse_alpha_blend.py` and `docs/research/material-fidelity.md` sections “Icebox Frost” through “StoneBrickWall roughness” give the following controls.

| Fixture | Bounded finding |
| --- | --- |
| SmRocks Num | A alpha. `L/19r8-ranked-proof/SmRocks-Num.scalars.reproduced.json` gives m≈4.39272022 and p≈4.45981216 at bytes 112 and 116. |
| `Rock_5_M1_BeachTileAMoss_MI`, Fracture/Breeze | B alpha from the B RGB sample, authored vertex alpha, unscaled B UVs in the checked case. Similar names to SmRocks do not imply the same alpha source. |
| Icebox MetalFrost | Low and Num candidates use B (Frost) alpha. Resources 0 and 2 give m=1, p=2.837061882019043. |
| Abyss `Rock_M1_BasaltB_Blend_MI` | BasaltC_DF is A, BasaltD_DF is B. Use **A** alpha. All six uniform resources give m=4, p=10, Low bytes 128/132 versus Medium and Num 112/116. |
| StoneBrickWall Num | Three cache-linked PS candidates use `saturate(MRA.g * RoughnessMult)`. Standard2D ordinal 2, numeric 5, byte 156, override 0.549028. Diffuse is ordinal 1, DiffuseColor.xyz and AO color.xyz at 80 and 112. No equivalent proof for all packed channels. |
| Ascent `Terracotta_M0_RoofTile_MI` | Archived flags for 27 SM6 pixel shaders report vertex RGB multiplication, nine with AO blend. Conditional linear RGB `lerp(diffuse*tint, AOcolor, mask²)*vertexRGB`. Plain multiply differs when mask is nonzero. |

**BasaltB material settings and inputs.** `L/19r8-basaltb-inputs/receipt.md` (`016c70a`), `bound.json`, `sample-profile.json` and `scalars-0.json` through `scalars-5.json`. Use Vertex Color, Use Alpha Power, Use Vertex Alpha and Use 2 Diffuse Maps enabled. Inherited reverse blend, B alpha and B scaling disabled. Low and Medium each have 16 memberships/8 digests, Num 8/8. Across the 24 SM6 digests both layers use TEXCOORD0.xy and View bias register 160 lane 0 with distinct handles. A alpha spans 0–1, B alpha constant 1. U spans −10.0703125 to 9.328125, V −22.25 to 15.4140625. Of 24 placements nine had varying weights. All-one weights cannot distinguish authored data from missing paint. SM5 here supports parameter evidence only.

**Terracotta example.** `L/matverify-out/final1/material-semantics.json`, `L/material-fidelity-terracotta-evidence.json`, `tools/diagnostics/materials/audit_terracotta_reference.py` and `tests/test_terracotta_ao_reference.py`. Ascent record 63 covered 194 placements and 74,109 triangles, 141 with exported vertex colour. A mask of 0.5 yields weight 0.25. Variant selection determines where the AO equation applies.

### Worked forward calculation — Foxtrot Rainpipe

**Recovered candidate computation and inputs.** `R/Report.md:197–240`, `R/checks/{test.comp,check.py,rain.py,results.txt}` and `L/retained-foxtrot-ao-20261216/19r11-foxtrot-placement-ao/placement-ao-input.json`. Static component `Foxtrot_Art_MidLower/Pipe_0_Bend53/StaticMeshComponent0`, mesh Rainpipe_0_100w, LOD GUID `795D91AF4680DF272AED8A85E34D24F7`. Rainpipe_0_MI lacks its own static permutation. BaseEnv_MAT_V4 Low SM6 resource 0 is `853B95F45B027F2F6AAFBEE4193AB0A74377F24C`. Candidate bytecode SHA-256 `61758f4c3d66491519c63c40c146483795ed404021d5a6383a6309a5f593639a`, dump `b60a015ba39349fb5653b9fc51d9c23766167e0d280d29036bdee0b9849f8a77`.

| Input | Evidence for this computation |
| --- | --- |
| t2/s1 | Rainpipe_0_M0_DF from child global Diffuse override. Image SHA-256 `f21cfe48f92a221db9308de2a411abce68a15a6d5f90fc34db6efbd6cb532104`. SampleBias at TEXCOORD0.xy. A different BaseEnv candidate uses t0/s0 for diffuse. |
| t1/s0 | AOMaterialMask1_122 red at TEXCOORD4.xy, squared after interpolation. |
| t0/s0 | HQ_Lightmap1_122 DXT5 1024², one sample L at (u,v/2). HQ/AO zero-based exports 14/6 correspond to package indices 15/7. |
| UV | Mesh channel 1, scale (.029296875,.05859375), bias (.71972656,.31445312). Supplying that result as TEXCOORD4 was an experiment assumption. |
| cb0 View | Byte 2448 diffuse override O, 2560 bias, 2600 unlit, 2784 indirect scale I. Values depend on view. |
| cb1 PrecomputedLightingBuffer | Byte 64 S0=(1.5827382,.60680777,1.1343981,.26059246), byte 96 A0=(.57472354,.53424555,.2887206,−5.75). |
| cb2 Material | Selection strength and RGB zero at 16/20, tint (2,2,2) at 48, AO colour (.046875 each) at 80, Low Brightness .35 at 92, Metallic 0 at 96, Min Light Brightness 0 at 120, AO scalar 1 at 128. Unsupported Float4 stores at 0,32,64 do not intersect these reads. |
| TEXCOORD7 F | Additive RGB and multiplicative alpha at the output. Fog interpretation remains provisional. |

The listing's `%30–32`, `%45–79`, `%84–123` and `%131–175` support the following reading under the supplied bindings.

```text
base = saturate(lerp(diffuse.rgb*tint, AOcolor, mask.r²) * lowBrightness)
light = (L.rgb²*S0.rgb + A0.rgb) * I * (exp2(L.a*S0.a + A0.a) − 0.01858136058)
floorValue = minLightBrightness > 0.99 ? 0 : minLightBrightness
light += saturate(floorValue − dot(light,(0.30,0.59,0.11)))
d = unlit ? base : base*(1−saturate(metallic))
shaded = (d*O.a + O.rgb)*(unlit ? 1 : light) + selectionRGB*selectionStrength
out.rgb = F.rgb + F.a*(unlit ? 1 : saturate(AOscalar))*shaded
out.a = 0
```

The unlit branch retains the material AO blend. This candidate omits the second HQ sample and stock directional multiplier. Applying them or relighting this output changes the computation.

**Numerical comparison.** Mesa llvmpipe LLVM 23.1.5 compute versus an independent instruction-specific evaluator, 2,048 seeded lit/unlit vectors, 8,192 channels, maximum absolute difference 2.193×10⁻⁶. Sixteen triangle centroids gave maximum 3.407×10⁻¹⁰, first compute RGB approximately (6.95674×10⁻⁵,3.53695×10⁻⁵,2.62895×10⁻⁵). The test assumed mip-zero bilinear filtering, sRGB diffuse, linear atlas data, neutral override, unit indirect scale, lit view and no fog contribution. Maximum red was only about 0.0000883. The functions agree numerically for the specified input assumptions. Brightness, interpolation and exact runtime selection are separate issues.

## Additional technical references

**Reference projects.** `docs/research/material-pipeline.md:82–106` identifies the following reference revisions. Compare their formats and algorithms with the relevant cook before adopting them. No code or graph from these projects is required by the findings.

- [UEShaderMapExtractor a508989](https://github.com/WistfulHopes/UEShaderMapExtractor/tree/a508989cdc2b38f9a280674445c66bd5ea9ef6df) provides a comparison for resource-hash membership and UE5.0–5.4 preshader parameter mapping. Compare opcode dispatch with `RT/Engine/Public/Shader/Preshader.h` and `RT/Engine/Private/Shader/Preshader.cpp`. Parameter names alone leave register and component assignments open.
- [SCSKiller 70aa79d](https://github.com/BlueHeisenberg/SCSKiller/tree/70aa79d9222f8a2c659872a5df1ff519d2ae9674) offers another grouped IoStore reader in UnrealReader.IoStoreArchive. Cross-check archive and platform identifiers before comparing output hashes.
- [Uiana 1b27bd4](https://github.com/djhaled/Uiana-MapImporter/tree/1b27bd4639ea038289133f1c8306d2fcd574280b), [Piana 136c6de](https://github.com/f0rmatme/Piana/tree/136c6def781600b4ccd968d673634b05c3fdaaa3) and [ValorantBrowser ca86fd2](https://github.com/Shreshth1x/ValorantBrowser/tree/ca86fd24bcb028d8b48512e70079332bd22e408b) offer community comparisons for BaseEnv blend graphs, shared blend groups and alpha shaping. Treat each as a hypothesis. SmRocks versus Moss is a direct test of any shared alpha rule.
- [Epic's material layers overview](https://dev.epicgames.com/documentation/unreal-engine/using-material-layers-in-unreal-engine) explains authored layers and blends. Use the target's cooked permutation and remapping data with the applicable engine rules.

## Compact reference fixtures

For development and debugging, reuse a small representative selection of the retained controls when useful. No new fixture system, evidence ledger or mandatory per-asset comparison is implied.

| Area | Useful example |
| --- | --- |
| Placement | UV2/UV3 examples and original instance indices; mesh reused by multiple placements with distinct bindings. |
| Sampling | Known BC4/DXT5 decode, alpha preservation and linear-light midpoint. |
| Material resolution | TreeBark swizzle/default addressing; SmRocks A-alpha versus Moss B-alpha; typed parameter identity. |
| Shader decoding | Ordered StoneBrickWall member hashes, null versus index zero, the two wrapper framing examples. |
| Lighting | Rainpipe arithmetic under specified inputs; lightmap registry joins and per-placement UV mappings. |

The supplied historical comparisons do not include synchronized native frame state. That limitation affects exact runtime-draw reproduction only, not the usability of the format and arithmetic findings.

## Appendix: acquisition and historical observations

These details retain useful byte-level controls and references from the legacy investigation. They are neither implementation requirements for the new downloader nor coverage targets for the new pipeline.

### Acquisition snapshot

**Observed.** `tools/locks/valorant-live.lock.json` records 58 files, sizes and SHA-256s, matching the inventory under `L/cache/riot/1559405B13B67E2B/containers/`. `manifest-meta.json` and the lock identify RMAN 2.1, ID `1559405B13B67E2B`, body offset 28, compressed length 17,220,759, total 17,221,043 bytes. Manifest SHA-256 `14278d4c000ea6529577a03864346440b2be11358028ee3e4ece8c7578e6296e`. The signature offset field recorded as 31,663,840 exceeds the file length. Its interpretation and authenticity are unresolved.

**Scope and observations.** Public patchline configuration identifies the manifest, whose file and bundle records identify container payloads. `docs/asset-acquisition.md` identifies [valordl](https://github.com/idkmaybedeveloper/valordl) at `fde4a85d5fd8fdd11be3e74fce941c8b41211d83`. Compare exact byte counts and digests against a trusted receipt. Names and rounded sizes are weak evidence. No independent signature or complete chunk integrity verification was established here. A later live manifest can select a different cook. Keep mappings, platform, container set and observed data tied to the same revision.

### Byte-level acquisition reference

**Observed.** The 58 receipts indicate adoption from an existing source. They do not prove the pinned downloader produced those bytes. In `manifest.rman` the magic is RMAN, bytes 4–5 are 2 and 1, LE u32 fields at 8 and 12 are body offset and compressed size, and LE u64 at 16 is the ID. The body leaves 256 trailing bytes. Compare `tools/valvis_map_pipeline/manifest.py` with nested `valordl` commit `fde4a85:internal/manifest/parse.go::Parse`, which decodes zstd frames and FlatBuffer records and ignores +24. The nested working copy has local modifications.

**Observed UTOC sample.** `pakchunk1-WindowsClient.utoc`, compared with `RT/Core/Internal/IO/IoStore.h`, `IoOffsetLength.h`, `RT/Core/Public/IO/IoChunkId.h::CreateIoChunkId` and `RT/Core/Private/IO/IoStore.cpp`. Offsets are bytes, integers little-endian unless specified. The mixed endianness is material.

| File offset | Target observation |
| --- | --- |
| 0, 16, 20 | `-==-` repeated four times, u8 version 5, u32 header size 144 |
| 24, 28, 32 | u32 counts 49,326 entries and 92,838 compressed blocks, block record size 12 |
| 36, 40, 44, 48, 52 | u32 method count 1, name width 32, block span 262,144, directory bytes 2,684,298, partition count 1 |
| 56, 80, 84, 96 | u64 container ID, flags 0x0D (no encryption bit here), 24,663 seeds, 0 overflow entries |
| 0x90 | 12-byte chunk IDs, u64 ID, big-endian u16 index, zero byte, type. First raw ID `45b15a384c39874200000001` |
| 0x908B8 | Per chunk, big-endian 40-bit logical offset and 40-bit length. First `0x01ebc80000` and `0x1e2e` |
| 0x1210E0 | After seed words, LE40 physical offset, LE24 packed and unpacked sizes, u8 codec. First two (0,408,408,0), (416,972,1763,1) |
| 0x2310A8 | Oodle padded to 32 bytes. Index 0 denotes raw data. |

For nonempty logical interval [o,o+n) with block span B, read blocks `floor(o/B)` through `floor((o+n−1)/B)` using their physical offsets, verify decoded lengths and retain the intersection with each logical block. Padded gaps invalidate summing packed lengths. Additional partitions and encrypted variants require their own flags and addressing.

### Historical shader association and trace counts

**Scope and observations.** `R/Report.md:129–150`, `R/association-index.csv`, `R/trace-index.csv`, `R/remaining-34.csv` and `R/associated-without-samples.csv` describe a 6,485-use union. 3,489 direct plus 2,962 inherited uses have candidate association, local bytecode and a trace record (38,249,822 triangles). At least one trace contains a sample on 6,417 uses (38,241,185 triangles). The two groups of 34 are **disjoint**. One lacks candidates (7,098 triangles), the other has traces without recorded samples (8,637). Inspect embedded level materials and WorldGrid provenance in the first group, procedural outputs and unsupported loads in the second.

The 489-use figure in `L/reconstruction-progress/report.md` describes a narrower sample. The 6,454 material records in earlier audits, 6,484 uses in a replay plan, 6,471 selected uses in the frozen-layout comparison and 6,485 in the union do not share a denominator. The bulk study in `docs/research/material-fidelity.md` reports 9,739 bytecode digests, 40,807 exact probe links and 101 hash-only links. These counts measure association and tracing, not finished materials. Deduplicate by the unit being measured. Keep repeated placements when weighting scene exposure and avoid charging a triangle once per candidate.

**Previously unmatched subset.** `R/remaining-34.csv` and `R/Report.md:145–148` break the missing associations into eleven WorldGrid uses, fourteen Port embedded dynamic instances, six sign uses with BMain/Bmain or BSite/Bsite differences, and three Range steps uses with `Stone_M2_Steps_MI1.Stone_M2_Steps_MI`. The last case separates package basename and export name. These are gaps in that particular union. Later mounted-export support (`98033c1`) addresses some of these cases; the earlier counts are historical.

**Additional association findings reported in Git records.** `98033c1` reports WorldGrid package ID `953039A7B296B2EE` and Stone `CEDC12AED8DB1007` with six Stone resource hashes. A missing export suffix yielded zero maps. `3a72346` reports five matching WorldGrid pixel digests across eleven uses, including tests rejecting a different container and truncated member. The cross-archive test compares uncompressed payload bytes after verifying the original library and ordered membership. Authored versus fallback assignment requires the effective material slot. `2ba351e` requires the parent export indices and an independently pinned mounted capture to attribute an embedded instance. `5c37672` records eleven case-only matches covering 616,480 triangles in the earlier cohort. `1d55578` records an Abyss glass SM6 Num case needing the Engine-mounted S_ReflActorIcon Texture2D as well as a caustics texture. The underlying cohorts differ; no combined coverage total is available.
