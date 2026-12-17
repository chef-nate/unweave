# Unreal Engine asset extraction and reconstruction references

**Search date** 2026-12-17. This catalogue combines projects gathered in a public-source search with references from the [Val-Viz-Lab investigation](legacy-knowledge-recovery.md). It records leads for future investigation. Listing a project adds no dependency or requirement.

**Primary** marks a starting point for a milestone, **Reference** a specific implementation to consult, **Lead** a narrower or unverified claim and **Historical** an older comparison. Descriptions reflect published documentation unless linked to project findings. Check source, target cook compatibility, fidelity and licensing before reuse. Use only authorised assets and code.

## Where to start

| Milestone | First questions |
| --- | --- |
| Extraction | Check the [CUE4Parse and Conversion comparison](interop.md#upstream-conversion-and-selective-reuse) before writing a reader. Compare [ExportSession](https://github.com/FabianFG/CUE4Parse/blob/master/CUE4Parse-Conversion/ExportSession.cs) at the historical pin and current upstream for world, landscape and spline dispatch, bounded parallel work and dependencies. Compare FortnitePorting, Uiana and the Session exporter for placement and reuse. Consult retoc for package and shader ordering. |
| Shader analysis | Start with local UE 5.3.2, UEShaderMapExtractor and DXC. Compare dxil-spirv and SPIRV-Tools where they can simplify instruction analysis. Keep original bindings available. |
| Material resolution | Establish where FortnitePortingMaterialPorter obtains its graphs, including submodules, access restrictions and editor or source assets. Check whether the technique applies to an ordinary cooked package before assuming graph recovery from DXIL. |
| Packaging | Start with glTF and fastgltf. Consider MaterialX or USD when an actual expression or scene relationship exceeds the target format. Editable UE assets are a separate possible use case. |

Follow the specific implementation question. There is no need to inspect every project, repeat previous experiments or adopt a reference project's file exchanges.

## Cooked asset extraction, inspection and archive repackaging

| Project | Relevance | Focus |
| --- | --- | --- |
| [FabianFG/CUE4Parse](https://github.com/FabianFG/CUE4Parse) | Primary | C# UE4/5 parser. Start with game-specific serializers, native object readers, IoStore, material resources and texture data. |
| [4sval/FModel](https://github.com/4sval/FModel) | Primary | CUE4Parse inspection UI. Compare how it exposes raw properties and converted assets. |
| [FModel/Snooper](https://github.com/FModel/Snooper) | Reference | OpenGL rendering of cooked assets. Compare mesh attributes, transforms and materials. |
| [trumank/retoc](https://github.com/trumank/retoc) | Primary | Rust IoStore reader and writer, Zen and legacy package conversion, dependencies, shader groups and ordered membership. |
| [trumank/repak](https://github.com/trumank/repak) | Reference | Rust PAK reading and writing, lazy access, index traversal and chunk extraction. |
| [atenfyr/UAssetAPI](https://github.com/atenfyr/UAssetAPI) | Primary | Low-level .NET asset reading and writing. Compare typed properties, mappings, object identity and serialisation round trips. |
| [atenfyr/UAssetGUI](https://github.com/atenfyr/UAssetGUI) | Reference | UAssetAPI inspection and editing for isolated format questions. |
| [gildor2/UEViewer](https://github.com/gildor2/UEViewer) | Reference | C++ viewer and exporter, especially UE4 meshes and textures. Check UE5 compatibility per feature. |
| [Archengius/ZenTools](https://github.com/Archengius/ZenTools) | Historical | Engine-native IoStore extraction, bulk data and package-store manifests. Upstream recommends retoc. |
| [rm-NoobInCoding/UnrealReZen](https://github.com/rm-NoobInCoding/UnrealReZen) | Reference | Zen asset repacking if UE-compatible IoStore output becomes necessary. |
| [MinshuG/pyUE4Parse](https://github.com/MinshuG/pyUE4Parse) | Reference | Python parser for small format comparisons and diagnostics. |
| [FabianFG/JFortniteParse](https://github.com/FabianFG/JFortniteParse) | Historical | Kotlin UE4 parser with older Fortnite and Valorant handling. |
| [BiscuitDoesStuff/UEPak](https://github.com/BiscuitDoesStuff/UEPak) | Lead | Headless CUE4Parse CLI advertising world enumeration and bulk glTF export. Check traversal in source. |
| [idkmaybedeveloper/valordl](https://github.com/idkmaybedeveloper/valordl) | Reference | Riot RMAN manifests and bundle retrieval for acquisition only. |

Use CUE4Parse for object access and retoc as an independent format reference. Avoid duplicate readers and loose-package conversion when the provider already exposes the data.

## Complete scene and material reconstruction

| Project | Relevance | Focus |
| --- | --- | --- |
| [h4lfheart/FortnitePorting](https://github.com/h4lfheart/FortnitePorting) | Primary | Environment export, meshes, materials, levels, foliage, landscapes, placement and Blender/Unreal plugins. |
| [kyoocreatives/FortnitePortingMaterialPorter](https://github.com/kyoocreatives/FortnitePortingMaterialPorter) | Primary investigation | Unofficial fork. Check [release claims](https://github.com/kyoocreatives/FortnitePortingMaterialPorter/releases) about graph reconstruction, actor overrides, custom primitive data, spline geometry and level instances against available source. |
| [djhaled/Uiana-MapImporter](https://github.com/djhaled/Uiana-MapImporter) | Primary | Valorant to UE5 editor. Compare C# extraction, actor associations, meshes, materials, decals, lighting and sublevels. |
| [daman2412/valorant-map-Piana](https://github.com/daman2412/valorant-map-Piana) | Reference | Legacy Piana fork for Valorant to Blender. Compare material graphs, layer blends and placement. The supplied search could not retrieve djhaled/Piana. |
| [Shreshth1x/ValorantBrowser](https://github.com/Shreshth1x/ValorantBrowser) | Reference | Community Blender port presented in a browser. Compare material translation and packaging only. It starts from converted assets and does not reproduce original lighting. |
| [h4lfheart/UEFormat](https://github.com/h4lfheart/UEFormat) | Primary | CUE4Parse/FModel and FortnitePorting interchange format. Compare preservation of geometry, attributes and animations in importers and exporters. |
| [Caliel666/session-map-exporter](https://github.com/Caliel666/session-map-exporter) | Primary investigation | Session Skate Sim world export through Conversion to USD/glTF. Inspect streamed sublevels, shared assets, landscapes and splines independently of its JSON and script workflow. |
| [skarndev/umodel_tools](https://github.com/skarndev/umodel_tools) | Primary reference | Multi-game Blender map importer. Check [documentation](https://skarndev.github.io/umodel_tools/), material profiles, game-specific substitutions, PBR and experimental lights. |
| [Amrsatrio/BlenderUmap](https://github.com/Amrsatrio/BlenderUmap) | Historical | Java Fortnite extraction and Blender instancing for older UE4 formats. |
| [TrevTV/BlenderUMap](https://github.com/TrevTV/BlenderUMap) | Reference | C#/CUE4Parse port of BlenderUmap. Compare actor traversal and placement. |
| [furymob-git/blender-umap-importer](https://github.com/furymob-git/blender-umap-importer) | Lead | Advertises transforms, ISM/HISM, vertex blending, decals and PBR mapping. Compare heuristics with shader computations. |
| [neptuwunium/io_import_psw](https://github.com/neptuwunium/io_import_psw) | Lead | PSW scene importer associated with a CUE4Parse AssetDumper fork and UEFormat. Compare scene representation. |
| [bananaturtlesandwich/stove](https://github.com/bananaturtlesandwich/stove) | Reference | Alpha Rust cooked-level editor. Inspect actor transforms, ownership and defaults. Material fidelity is outside this comparison. |

## Cooked assets to editable Unreal projects

| Project | Relevance | Focus |
| --- | --- | --- |
| [Archengius/UEAssetToolkit](https://github.com/Archengius/UEAssetToolkit) | Primary reference | Editor plugin, asset regeneration and dependency ordering. The original dumper assumes an authorised runtime plugin workflow. |
| [LongerWarrior/UEAssetToolkitGenerator](https://github.com/LongerWarrior/UEAssetToolkitGenerator) | Primary reference | Offline serialisation using UAssetAPI and CUE4Parse. Documented target is UE4.25–4.27. UE5.3 applicability needs investigation. |
| [DRG-Modding/Community-Modkit](https://github.com/DRG-Modding/Community-Modkit) | Reference | Game-specific modkit using generated asset information. Inspect regeneration, defaults and imports. |
| [ODModdingHub/UE4Decompiler](https://github.com/ODModdingHub/UE4Decompiler) | Lead | Advertises UE4/5 editable project recovery, C++ stubs and interchange export. Check source and demonstrated results before relying on these claims. |
| [Epic — Working with Cooked Content](https://dev.epicgames.com/documentation/en-us/unreal-engine/working-with-cooked-content-in-the-unreal-engine) | Primary documentation | Editor limitations, supported classes and package references. Cooking can remove editable material graphs. |

## Shader archives, material uniforms and computational analysis

| Project | Relevance | Focus |
| --- | --- | --- |
| [WistfulHopes/UEShaderMapExtractor](https://github.com/WistfulHopes/UEShaderMapExtractor) | Primary | Matches ordered material shader maps to archive hashes and extracts bytes. Compare UE5.0–5.4 preshader-to-buffer mapping with engine definitions. |
| [retoc shader_library.rs](https://github.com/trumank/retoc/blob/885a8dae740cb1ce1e41ff2e74f67f9f0c118237/retoc/src/shader_library.rs) | Primary | Historical grouped archive extraction and conversion. Compare with upstream changes. |
| [BlueHeisenberg/SCSKiller](https://github.com/BlueHeisenberg/SCSKiller) | Primary reference | Offline shader-library reading, metadata and pipeline preparation across games. Runtime recording is outside scope. |
| [microsoft/DirectXShaderCompiler](https://github.com/microsoft/DirectXShaderCompiler) | Primary | DXIL containers, disassembly, reflection, operations and compiler IR. Recover register identity from original metadata. |
| [HansKristian-Work/dxil-spirv](https://github.com/HansKristian-Work/dxil-spirv) | Primary | DXIL/SM6 to SPIR-V and related legacy DXBC converter. Inspect the C API, LLVM subset and resource mapping. |
| [KhronosGroup/SPIRV-Tools](https://github.com/KhronosGroup/SPIRV-Tools) | Primary | Assembly, disassembly, validation and optimisation. Inspect IR, instructions and def-use management. Internal APIs may need pinning. Material expressions still require interpretation. |
| [KhronosGroup/SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) | Primary | Reflection and language translation for inspecting expressions and resource associations. |
| [KhronosGroup/SPIRV-Reflect](https://github.com/KhronosGroup/SPIRV-Reflect) | Reference | Lightweight C/C++ descriptor and buffer reflection. Compare with SPIRV-Cross before adding overlapping functionality. |
| [KhronosGroup/SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers) | Reference | Official opcodes, grammar and headers. |
| [llvm/llvm-project](https://github.com/llvm/llvm-project) | Reference | Bitcode, SSA, control flow and data flow. Check compatibility with the DXC LLVM dialect. |
| [YYadorigi/HLSL-Decompiler](https://github.com/YYadorigi/HLSL-Decompiler) | Reference | DXBC, DXIL and SPIR-V to HLSL workflows. Compare dependencies and readability. Generated HLSL cannot establish the original source. |
| [Quon/HLSLDecompiler](https://github.com/Quon/HLSLDecompiler) | Historical | DXBC to HLSL if SM4/5 support becomes necessary. |
| [baldurk/renderdoc](https://github.com/baldurk/renderdoc) | Reference | Shader and pipeline inspection of authorised captures from controlled applications or a future renderer. |
| [Khronos SPIR-V registry](https://registry.khronos.org/SPIR-V/) | Primary documentation | Instruction, execution and memory-model semantics. |
| [DXIL specification](https://github.com/microsoft/DirectXShaderCompiler/blob/main/docs/DXIL.rst) | Primary documentation | Intrinsics, metadata, signatures, resources, precision and operations. |
| [LLVM DirectX container specification](https://llvm.org/docs/DirectX/DXContainer.html) | Primary documentation | DXBC container layout and individual parts. |

Preserve wrapped members and Unreal metadata separately from shader translation. The [recovered comparison](legacy-knowledge-recovery.md#choosing-a-representation-for-analysis) covers 27 distinct SM6 programs translated with dxil-spirv and SPIRV-Cross under the logical-address profile. Check remapped bindings, representation and precision against original DXIL.

## Engine source reading guide

Prefer the local UE 5.3.2 source matching the cook. [Unreal Engine upstream](https://github.com/EpicGames/UnrealEngine) requires Epic-linked GitHub access. Check engine licensing separately before reusing code. See also [Epic's material layers guide](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-material-layers-in-unreal-engine).

Paths below start at `Engine/Source/Runtime/` unless otherwise indicated.

| Source | Questions |
| --- | --- |
| `Core/`, `CoreUObject/` | IoStore, package store, names, object serialisation and bulk data |
| `Engine/Classes/Components/`, `Engine/Public/StaticMeshResources.h` | Transforms, component overrides, LODs and vertex/index buffers |
| `Engine/Private/Materials/MaterialInstance.cpp` | Parameter lookup, parent remaps, static resources and cached defaults |
| `Engine/Private/Materials/MaterialUniformExpressions.cpp` | Uniform expressions, preshader storage, resource binding and layout construction |
| `Engine/Public/Shader/Preshader.h`, `Engine/Private/Shader/Preshader.cpp` | Opcode semantics and typed values |
| `RenderCore/`, `RHI/` | Shader archives, frozen layouts, pipeline state and resource tables |
| `Renderer/Private/BasePassRendering.cpp` | Selection by vertex factory, pass, quality and lighting policy |
| Under `Engine/Shaders/Private/` see `LocalVertexFactory.ush`, `BasePassPixelShader.usf`, `LightmapCommon.ush`, `Common.ush` | Vertex inputs, interpolants, outputs, lighting and normal decoding |
| `Engine/Classes/Engine/MapBuildDataRegistry.h` | Baked lightmaps, shadow maps and reflection data |

## Texture, mesh and packaging candidates

Evaluate these when the corresponding milestone needs them.

| Project | Purpose |
| --- | --- |
| [iOrange/bcdec](https://github.com/iOrange/bcdec) | Compact C BC1–BC7 decoder. Useful as a reference or candidate when simplicity matters more than peak speed. |
| [microsoft/DirectXTex](https://github.com/microsoft/DirectXTex) | DDS, texture formats, block compression, mips and numerical references. Check required Linux features. |
| [AssetRipper/AssetRipper.TextureDecoder](https://github.com/AssetRipper/AssetRipper.TextureDecoder) | Managed decoder used by Conversion. Compare existing support before writing texture routines. |
| [KhronosGroup/KTX-Software](https://github.com/KhronosGroup/KTX-Software) | KTX/KTX2 packaging and transcoding for later export optimisation. |
| [zeux/meshoptimizer](https://github.com/zeux/meshoptimizer) | Mesh optimisation, compression and gltfpack. Preserve index associations, UVs and vertex paint when reordering. |
| [spnda/fastgltf](https://github.com/spnda/fastgltf) | Native glTF reader, writer and schema support. First packaging candidate. |
| [KhronosGroup/glTF](https://github.com/KhronosGroup/glTF) | Specification and extensions, especially instancing and material limits. |
| [KhronosGroup/glTF-Validator](https://github.com/KhronosGroup/glTF-Validator) | Existing export-format checks. |
| [KhronosGroup/glTF-Sample-Viewer](https://github.com/KhronosGroup/glTF-Sample-Viewer) | Standards-oriented GLB/glTF preview for basic output checks. |
| [AcademySoftwareFoundation/MaterialX](https://github.com/AcademySoftwareFoundation/MaterialX) | Expression graphs, standard nodes and shader generation for richer interchange. Requires recovered material semantics as input. |
| [PixarAnimationStudios/OpenUSD](https://github.com/PixarAnimationStudios/OpenUSD) | Hierarchy, shared assets and material references if GLB and extensions prove insufficient. |
| [google/filament](https://github.com/google/filament) | Native PBR rendering and asset loading for a possible future viewer. |

The [architecture](../architecture/overview.md) already covers [FTXUI](https://github.com/ArthurSonzogni/FTXUI) for the dashboard, [oneTBB](https://github.com/uxlfoundation/oneTBB) for useful native parallelism and [native .NET hosting](https://learn.microsoft.com/en-us/dotnet/core/tutorials/netcore-hosting) for interop. [Zensical](https://github.com/zensical/zensical) builds the documentation.

## Broader discovery references

- [UE-Modding-Tools](https://github.com/Buckminsterfullerene02/UE-Modding-Tools) indexes specialist tools.
- [UE-Modding-Guides](https://github.com/Buckminsterfullerene02/UE-Modding-Guides) covers archive extraction and serialisation workflows.
- [FModel organisation](https://github.com/FModel) tracks related tools and game compatibility.

## Legacy revision anchors

Use these historical revisions to interpret prior observations. They do not select new dependencies. The Piana revision comes from the recovered report and identifies a different checkout from the fork above.

| Project | Historical revision |
| --- | --- |
| CUE4Parse and Conversion comparison base | `f2add6564b4b0b0a2e94bec24cdcee25d5281b9c` |
| retoc | `885a8dae740cb1ce1e41ff2e74f67f9f0c118237` |
| UEShaderMapExtractor | `a508989cdc2b38f9a280674445c66bd5ea9ef6df` |
| SCSKiller | `70aa79d9222f8a2c659872a5df1ff519d2ae9674` |
| Uiana | `1b27bd4639ea038289133f1c8306d2fcd574280b` |
| [Piana](https://github.com/f0rmatme/Piana/tree/136c6def781600b4ccd968d673634b05c3fdaaa3) | `136c6def781600b4ccd968d673634b05c3fdaaa3` |
| ValorantBrowser | `ca86fd24bcb028d8b48512e70079332bd22e408b` |
| valordl | `fde4a85d5fd8fdd11be3e74fce941c8b41211d83` |
| dxil-spirv | `a696bb6` |
| SPIRV-Cross | `d8e3e2b` |
