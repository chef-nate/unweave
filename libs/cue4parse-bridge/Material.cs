using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using CUE4Parse.UE4.Assets;
using CUE4Parse.UE4.Assets.Exports.Material;
using CUE4Parse.UE4.Assets.Objects;
using CUE4Parse.UE4.Assets.Objects.Properties;
using CUE4Parse.UE4.Objects.Core.Math;
using CUE4Parse.UE4.Objects.UObject;

namespace Unweave;

public static unsafe partial class Bridge
{
    // One callback per export. Keep the declaring object's arrays in source order.
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int ReadMaterial(nint session, PathView* input, nint context,
        delegate* unmanaged[Cdecl]<nint, byte*, int, int> receive, byte* error, int size)
    {
        string path = "";
        try
        {
            path = input->ToString();
            int dot = path.IndexOf('.', path.LastIndexOf('/') + 1);
            if (!path.StartsWith('/') || dot < 1) throw new ArgumentException("Expected /Root/Package.Material");
            var provider = (CookProvider)GCHandle.FromIntPtr(session).Target!;
            provider.EnsureVirtualPaths();
            var selected = SelectExport(provider.LoadPackage(path[..dot]), path[(dot + 1)..]);
            if (selected.Object?.Value is not UMaterialInterface material)
                throw new InvalidDataException("Expected a material export");
            var buffer = provider.MaterialBuffer;
            buffer.SetLength(0);
            using var writer = new BinaryWriter(buffer, System.Text.Encoding.UTF8, leaveOpen: true);
            Identity(writer, selected);
            WriteMaterial(writer, material);
            fixed (byte* bytes = buffer.GetBuffer())
                if (receive(context, bytes, checked((int)buffer.Length)) != 0)
                    throw new InvalidDataException("Rejected material data");
            return 0;
        }
        catch (Exception e)
        {
            Error(error, size, $"Reading material '{path}': {e.GetBaseException().Message}");
            return -1;
        }
    }

    private static void Identity(BinaryWriter w, ResolvedObject obj)
    {
        w.Write(obj.GetPathName());
        w.Write(obj.Class?.Name.Text ?? "");
        w.Write(obj.Package.ArchiveName ?? "");
        w.Write(obj.ExportIndex);
    }

    private static void Link(BinaryWriter w, FPackageIndex? link)
    {
        w.Write(link?.Index ?? 0);
        var obj = link is { IsNull: false } ? link.ResolvedObject : null;
        w.Write(obj != null);
        if (obj != null) Identity(w, obj);
    }

    private static void Key(BinaryWriter w, FName? name, int? association, int? index)
    {
        w.Write(name?.Text ?? "");
        w.Write(name?.Number ?? -1);
        w.Write(association ?? -1);
        w.Write(index ?? int.MinValue);
    }

    private static void WriteMaterial(BinaryWriter w, UMaterialInterface material)
    {
        var instance = material as UMaterialInstance;
        w.Write(instance != null);
        Link(w, instance?.Parent);
        w.Write(instance?.bHasStaticPermutationResource == true);
        var cache = material.CachedExpressionData;
        w.Write(cache != null);
        var issues = new List<string>();
        if (material.InlineReadError is { } error) issues.Add("Inline shader map read: " + error);
        void Parameter(byte kind, FMaterialParameterInfo? info, FName? legacy, string guid)
        {
            w.Write(kind);
            Key(w, info?.Name ?? legacy, (int?)info?.Association, info?.Index);
            w.Write(legacy?.Text ?? "");
            w.Write(guid);
        }
        if (instance is UMaterialInstanceConstant c)
        {
            foreach (var p in c.ScalarParameterValues)
            {
                Parameter(1, p.ParameterInfo, p.ParameterName, p.ExpressionGUID.ToString());
                w.Write(p.ParameterValue);
            }
            foreach (var p in c.VectorParameterValues)
            {
                Parameter(2, p.ParameterInfo, p.ParameterName, p.ExpressionGUID.ToString());
                w.Write(p.ParameterValue != null);
                if (p.ParameterValue is { } v)
                {
                    w.Write(v.R); w.Write(v.G); w.Write(v.B); w.Write(v.A);
                }
            }
            foreach (var p in c.TextureParameterValues)
            {
                Parameter(3, p.ParameterInfo, p.ParameterName, p.ExpressionGUID.ToString());
                Link(w, p.ParameterValue);
            }
        }
        if (instance?.StaticParameters is { } stat)
        {
            foreach (var p in stat.StaticSwitchParameters)
            {
                Parameter(4, p.ParameterInfo, null, p.ExpressionGuid.ToString());
                w.Write(p.bOverride); w.Write(p.Value);
            }
            foreach (var p in stat.StaticComponentMaskParameters)
            {
                Parameter(5, p.ParameterInfo, null, p.ExpressionGuid.ToString());
                w.Write(p.bOverride); w.Write(p.R); w.Write(p.G); w.Write(p.B); w.Write(p.A);
            }
            foreach (var p in stat.MaterialLayersParameters ?? [])
            {
                Parameter(6, p.ParameterInfo, null, p.ExpressionGuid.ToString());
                w.Write(p.bOverride);
                w.Write(p.Value?.KeyString ?? "");
            }
        }
        w.Write((byte)0);
        if (cache != null) WriteDefaults(w, cache, issues);
        w.Write((byte)255);
        var remap = instance?.CachedData?.Properties.Find(t => t.Name.Text == "ParentLayerIndexRemap");
        var refs = cache?.Properties.Find(t => t.Name.Text == "ReferencedTextures");
        if (remap?.Tag is ArrayProperty { Value: { } indices } && indices.Properties.All(x => x is IntProperty))
        {
            w.Write(indices.Properties.Count);
            foreach (IntProperty value in indices.Properties) w.Write(value.Value);
        }
        else
        {
            w.Write(-1);
            if (remap != null) issues.Add("Unreadable ParentLayerIndexRemap");
        }
        if (refs?.Tag is ArrayProperty { Value: { } objects } && objects.Properties.All(x => x is ObjectProperty))
        {
            w.Write(objects.Properties.Count);
            foreach (ObjectProperty value in objects.Properties) Link(w, value.Value);
        }
        else
        {
            w.Write(-1);
            if (refs != null) issues.Add("Unreadable ReferencedTextures");
        }
        w.Write(material.LoadedMaterialResources?.Count ?? 0);
        foreach (var resource in material.LoadedMaterialResources ?? []) WriteResource(w, resource, issues);
        w.Write(issues.Count);
        foreach (var issue in issues) w.Write(issue);

        // Preserve serialized values and override bits independently. The typed
        // projection drops e.g. bOverride_ShadingModel and fills absent defaults.
        WriteFields(w, material.Properties.Where(t => t.Name.Text is
            "BasePropertyOverrides" or "BlendMode" or "ShadingModel" or "TwoSided" or
            "OpacityMaskClipValue" or "DitheredLODTransition" or "bCastDynamicShadowAsMasked" or
            "MaterialDomain" or "bDisableDepthTest" or "bIsMasked" or "FontParameterValues" or
            "DoubleVectorParameterValues" or "RuntimeVirtualTextureParameterValues" or
            "SparseVolumeTextureParameterValues"));
        if (cache != null)
            WriteFields(w, cache.Properties.Where(t => t.Name.Text is "MaterialLayers" or "bHasMaterialLayers"));
    }

    // RuntimeEntries is a fixed array indexed by EMaterialParameterType.
    private static void WriteDefaults(BinaryWriter w, FStructFallback cache, List<string> issues)
    {
        string[] fields = ["ScalarValues", "VectorValues", "DoubleVectorValues", "TextureValues",
            "FontValues", "RuntimeVirtualTextureValues", "SparseVolumeTextureValues", "StaticSwitchValues"];
        for (byte slot = 0; slot < fields.Length; ++slot)
        {
            string field = fields[slot];
            var tag = cache.Properties.Find(t => t.Name.Text == field);
            var entry = cache.Properties.Find(t => t.Name.Text == "RuntimeEntries" && t.ArrayIndex == slot);
            if (tag == null && entry == null) continue;
            if (tag?.Tag is not ArrayProperty { Value: { } values } ||
                entry?.Tag?.GetValue(typeof(FStructFallback)) is not FStructFallback table ||
                !table.TryGetValue(out FMaterialParameterInfo[] names, "ParameterInfoSet") ||
                names.Length != values.Properties.Count)
            {
                issues.Add($"Unpaired cached {field}");
                continue;
            }
            if (names.Length == 0) continue;
            string? companion = slot switch {
                0 => "ScalarPrimitiveDataIndexValues", 1 => "VectorPrimitiveDataIndexValues",
                4 => "FontPageValues", 7 => "DynamicSwitchValues", _ => null
            };
            var extra = companion == null ? null :
                (cache.Properties.Find(t => t.Name.Text == companion)?.Tag as ArrayProperty)?.Value;
            if (companion != null && extra?.Properties.Count != names.Length)
            {
                issues.Add($"Unpaired cached {companion}");
                extra = null;
            }
            for (int i = 0; i < names.Length; ++i)
            {
                var p = names[i];
                w.Write(slot);
                Key(w, p.Name, (int)p.Association, p.Index);
                var value = values.Properties[i];
                switch (slot)
                {
                    case 0: w.Write(((FloatProperty)value).Value); break;
                    case 1:
                        var c = (FLinearColor)value.GetValue(typeof(FLinearColor))!;
                        w.Write(c.R); w.Write(c.G); w.Write(c.B); w.Write(c.A);
                        break;
                    case 2:
                        var v = (TIntVector4<double>)value.GetValue(typeof(TIntVector4<double>))!;
                        w.Write(v.X); w.Write(v.Y); w.Write(v.Z); w.Write(v.W);
                        break;
                    case 7: w.Write(((BoolProperty)value).Value); break;
                    default: w.Write(((SoftObjectProperty)value).Value.ToString()); break;
                }
                w.Write(extra != null);
                if (extra != null)
                {
                    if (slot == 7) w.Write(((BoolProperty)extra.Properties[i]).Value);
                    else w.Write(((IntProperty)extra.Properties[i]).Value);
                }
            }
        }
    }

    private static void WriteResource(BinaryWriter w, FMaterialResource resource, List<string> issues)
    {
        void Bytes(byte[]? data)
        {
            w.Write(data?.Length ?? 0);
            if (data != null) w.Write(data);
        }
        void Info(FMemoryImageMaterialParameterInfo? p) =>
            Key(w, p?.Name, (int?)p?.Association, p?.Index);
        var map = resource.LoadedShaderMap;
        w.Write(map != null);
        if (map == null) { issues.Add("Missing shader map"); return; }
        w.Write(map.ResourceHash?.ToString() ?? "");
        w.Write(map.ShaderPlatform.ToString());
        w.Write(map.ShaderMapId.QualityLevel.ToString());
        w.Write(map.ShaderMapId.FeatureLevel.ToString());
        w.Write(map.ShaderMapId.CookedShaderMapIdHash?.ToString() ?? "");
        Bytes(map.FrozenArchive?.FrozenObject);
        if (map.FrozenArchive is { } image && map.PointerTable is FShaderMapPointerTable table &&
            map.Content is FMaterialShaderMapContent content)
        {
            w.Write(true);
            w.Write((int)image.LayoutParameters.MaxFieldAlignment);
            w.Write((uint)image.LayoutParameters.Flags);
            foreach (var names in new[] { image.ScriptNames, image.MinimalNames })
            {
                w.Write(names.Length);
                foreach (var name in names)
                {
                    w.Write(name.Name.Text);
                    w.Write(name.Patches.Length);
                    foreach (var patch in name.Patches) w.Write((int)patch.Offset);
                }
            }
            w.Write(image.VTables.Length);
            foreach (var v in image.VTables)
            {
                w.Write(v.TypeNameHash);
                w.Write(v.Patches.Length);
                foreach (var p in v.Patches) { w.Write(p.VTableOffset); w.Write(p.Offset); }
            }
            foreach (var types in new[] { table.Types, table.VFTypes })
            {
                w.Write(types.Length);
                foreach (var type in types) w.Write(type.Hash);
            }
            w.Write(table.TypeDependencies.Length);
            foreach (var d in table.TypeDependencies)
            {
                w.Write(d.Name.ToString() ?? ""); w.Write(d.SavedLayoutSize); w.Write(d.SavedLayoutHash.ToString());
            }
            void Shader(FShader? shader, int permutation)
            {
                w.Write(permutation);
                w.Write(shader != null);
                if (shader == null) return;
                w.Write(shader.Type.Hash);
                w.Write((int)shader.Target.Frequency);
                w.Write(shader.ResourceIndex);
                w.Write(shader.SortKey);
                w.Write(shader.Bindings.StructureLayoutHash);
                w.Write((int)shader.Bindings.RootParameterBufferIndex);
                w.Write(shader.UniformBufferParameterStructs.Length);
                foreach (var item in shader.UniformBufferParameterStructs) w.Write(item.Hash);
                w.Write(shader.UniformBufferParameters.Length);
                foreach (var item in shader.UniformBufferParameters) w.Write((int)item.BaseIndex);
                w.Write(shader.Bindings.ResourceParameters?.Length ?? 0);
                foreach (var item in shader.Bindings.ResourceParameters ?? [])
                {
                    w.Write((int)item.ByteOffset); w.Write((int)item.BaseIndex); w.Write((int)item.BaseType);
                }
            }
            void Rows(FShaderMapContent group)
            {
                if (group.Shaders.Length != group.ShaderPermutations.Length ||
                    group.Shaders.Length != group.ShaderTypes.Length) throw new InvalidDataException("Shader array mismatch");
                w.Write(group.Shaders.Length);
                for (int i = 0; i < group.Shaders.Length; ++i)
                {
                    if (group.Shaders[i].Type.Hash != group.ShaderTypes[i].Hash)
                        throw new InvalidDataException("Shader type mismatch");
                    Shader(group.Shaders[i], group.ShaderPermutations[i]);
                }
                w.Write(group.ShaderPipelines.Length);
                foreach (var pipeline in group.ShaderPipelines)
                {
                    w.Write(pipeline.TypeName.Hash);
                    if (pipeline.Shaders.Length != pipeline.PermutationIds.Length)
                        throw new InvalidDataException("Pipeline permutation mismatch");
                    w.Write(pipeline.Shaders.Length);
                    for (int i = 0; i < pipeline.Shaders.Length; ++i)
                        Shader(pipeline.Shaders[i], pipeline.PermutationIds[i]);
                }
            }
            Rows(content);
            w.Write(content.OrderedMeshShaderMaps.Length);
            foreach (var mesh in content.OrderedMeshShaderMaps)
            {
                w.Write(mesh.VertexFactoryTypeName.Hash);
                Rows(mesh);
            }
        }
        else
        {
            w.Write(false);
            issues.Add("Missing frozen shader metadata");
        }
        var u = (map.Content as FMaterialShaderMapContent)?.MaterialCompilationOutput.UniformExpressionSet;
        w.Write(u != null);
        if (u == null) { issues.Add("Missing uniform expressions"); return; }
        w.Write(u.ParameterCollections?.Length ?? 0);
        foreach (var id in u.ParameterCollections ?? []) w.Write(id.ToString());
        w.Write(u.VTStacks?.Length ?? 0);
        foreach (var stack in u.VTStacks ?? [])
        {
            w.Write(stack.NumLayers);
            foreach (var index in stack.LayerUniformExpressionIndices) w.Write(index);
            w.Write(stack.PreallocatedStackTextureIndex);
        }
        Bytes(u.DefaultValues);
        w.Write(u.UniformNumericParameters?.Length ?? 0);
        foreach (var p in u.UniformNumericParameters ?? [])
        {
            Info(p.ParameterInfo); w.Write(p.ParameterType.ToString()); w.Write((int)p.DefaultValueOffset);
        }
        w.Write(u.UniformTextureParameters?.Length ?? 0);
        foreach (var group in u.UniformTextureParameters ?? [])
        {
            w.Write(group?.Length ?? 0);
            foreach (var p in group ?? [])
            {
                Info(p.ParameterInfo); w.Write((int)p.TextureIndex); w.Write(p.SamplerSource.ToString());
                w.Write((int)p.VirtualTextureLayerIndex);
            }
        }
        var layout = u.UniformBufferLayoutInitializer;
        w.Write(layout != null);
        if (layout != null)
        {
            w.Write(layout.Name ?? ""); w.Write((int)layout.Flags);
            w.Write((uint)layout.Hash); w.Write((uint)layout.ConstantBufferSize);
            w.Write((int)layout.StaticSlot); w.Write((int)layout.BindingFlags);
            w.Write(layout.Resources?.Length ?? 0);
            foreach (var item in layout.Resources ?? [])
            {
                w.Write((int)item.MemberOffset); w.Write((int)item.MemberType);
            }
        }
        else issues.Add("Missing uniform buffer layout");
        var data = u.UniformPreshaderData;
        w.Write((int)u.UniformPreshaderBufferSize);
        Bytes(data.Data);
        w.Write(data.NamesOffset?.Length ?? 0);
        foreach (var offset in data.NamesOffset ?? []) w.Write(offset);
        w.Write(data.Names?.Length ?? 0);
        foreach (var name in data.Names ?? []) w.Write(name.ToString());
        w.Write(u.UniformPreshaders?.Length ?? 0);
        foreach (var header in u.UniformPreshaders ?? [])
        {
            var h = header as FMaterialUniformPreshaderHeader_5_1;
            w.Write((uint)header.OpcodeOffset); w.Write((uint)header.OpcodeSize);
            w.Write((int?)h?.FieldIndex ?? -1); w.Write((int?)h?.NumFields ?? -1);
            if (h == null) issues.Add("Unsupported preshader header");
        }
        w.Write(u.UniformPreshaderFields?.Length ?? 0);
        foreach (var field in u.UniformPreshaderFields ?? [])
        {
            w.Write((int)field.BufferOffset); w.Write((int)field.ComponentIndex); w.Write(field.Type.ToString());
        }
        if (data.bPreshader2 || data.bPreFixup || data.StructTypes is { Length: > 0 } ||
            u.UniformExternalTextureParameters is { Length: > 0 } || u.UniformScalarPreshaders is { Length: > 0 } ||
            u.UniformVectorPreshaders is { Length: > 0 })
            issues.Add("Additional uniform metadata retained only in frozen image");
    }
}
