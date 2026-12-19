using CUE4Parse.UE4.Assets.Exports;
using CUE4Parse.UE4.Assets.Exports.BuildData;
using CUE4Parse.UE4.Assets.Objects;
using CUE4Parse.UE4.Assets.Objects.Properties;
using CUE4Parse.UE4.Objects.Core.Math;
using CUE4Parse.UE4.Objects.Core.Misc;
using CUE4Parse.UE4.Objects.UObject;

namespace Unweave;

public static unsafe partial class Bridge
{
    private static void Lighting(LevelBatch batch, FPackageIndex? index)
    {
        if (index == null || index.IsNull) return;
        using var buffer = new MemoryStream();
        using var w = new BinaryWriter(buffer);
        Link(w, index);
        void Pair(FVector2D? v)
        {
            w.Write(v.HasValue);
            if (v is { } p) { w.Write(p.X); w.Write(p.Y); }
        }
        void Four(FVector4 p) { w.Write(p.X); w.Write(p.Y); w.Write(p.Z); w.Write(p.W); }
        void Coefficients(FVector4[]? vectors)
        {
            w.Write(vectors?.Length ?? 0);
            foreach (var v in vectors ?? []) Four(v);
        }
        void Textures(FPackageIndex[]? textures)
        {
            w.Write(textures?.Length ?? 0);
            foreach (var texture in textures ?? []) Link(w, texture);
        }
        void Guids(FGuid[]? guids)
        {
            w.Write(guids?.Length ?? 0);
            foreach (var guid in guids ?? []) w.Write(guid.ToString());
        }
        void Shadow(bool[]? channels, FVector4? penumbra)
        {
            w.Write(channels?.Length ?? 0);
            foreach (var valid in channels ?? []) w.Write(valid);
            w.Write(penumbra.HasValue);
            if (penumbra is { } value) Four(value);
        }
        var registry = index.ResolvedObject?.Object?.Value as UMapBuildDataRegistry;
        if (registry == null) batch.Issue($"Unresolved build registry {index.Index}");
        w.Write(registry?.MeshBuildData?.Count ?? 0);
        foreach (var (id, mesh) in registry?.MeshBuildData ?? [])
        {
            w.Write(id.ToString());
            w.Write(mesh.LightMap?.GetType().Name ?? "");
            Guids(mesh.LightMap?.LightGuids);
            if (mesh.LightMap is FLightMap2D light)
            {
                Pair(light.CoordinateScale); Pair(light.CoordinateBias);
                Textures(light.Textures); Textures(light.VirtualTextures);
                Link(w, light.SkyOcclusionTexture); Link(w, light.AOMaterialMaskTexture);
                Link(w, light.ShadowMapTexture);
                Coefficients(light.ScaleVectors); Coefficients(light.AddVectors);
                Shadow(light.bShadowChannelValid, light.InvUniformPenumbraSize);
            }
            else if (mesh.LightMap != null) batch.Issue($"Unsupported lightmap {id}");
            w.Write(mesh.ShadowMap?.GetType().Name ?? "");
            Guids(mesh.ShadowMap?.LightGuids);
            if (mesh.ShadowMap is FShadowMap2D shadow)
            {
                Pair(shadow.CoordinateScale); Pair(shadow.CoordinateBias); Link(w, shadow.Texture);
                Shadow(shadow.bChannelValid, shadow.InvUniformPenumbraSize);
            }
            else if (mesh.ShadowMap != null) batch.Issue($"Unsupported shadow map {id}");
            Guids(mesh.IrrelevantLights);
            w.Write(mesh.PerInstanceLightmapData?.Length ?? 0);
            foreach (var instance in mesh.PerInstanceLightmapData ?? [])
            {
                w.Write(instance.LightmapUVBias.X); w.Write(instance.LightmapUVBias.Y);
                w.Write(instance.ShadowmapUVBias.X); w.Write(instance.ShadowmapUVBias.Y);
            }
        }
        int length = checked((int)buffer.Length);
        buffer.GetBuffer().AsSpan(0, length).CopyTo(batch.Payload<byte>(new SceneRow { Kind = SceneKind.Registry }, length));
    }

    private static void EnvironmentFields(LevelBatch batch, UObject obj, int export)
    {
        using var buffer = new MemoryStream();
        using var w = new BinaryWriter(buffer);
        WriteFields(w, obj.Properties);
        int length = checked((int)buffer.Length);
        buffer.GetBuffer().AsSpan(0, length).CopyTo(batch.Payload<byte>(
            new SceneRow { Kind = SceneKind.Environment, Index = export }, length));
    }

    private static void WriteFields(BinaryWriter w, IEnumerable<FPropertyTag> properties)
    {
        void Fields(IEnumerable<FPropertyTag> tags, string prefix)
        {
            foreach (var field in tags)
            {
                string name = prefix + field.Name.Text;
                var value = field.Tag?.GenericValue;
                if (field.Tag is ArrayProperty { Value: { } array })
                {
                    w.Write(name + ".Count");
                    w.Write(field.ArrayIndex);
                    w.Write((byte)3);
                    w.Write(array.Properties.Count);
                    for (int i = 0; i < array.Properties.Count; ++i)
                        WriteField($"{name}[{i}]", i, array.Properties[i].GenericValue);
                }
                else WriteField(name, field.ArrayIndex, value);
            }
        }
        void WriteField(string name, int index, object? value)
        {
            if (value is FScriptStruct wrapper) value = wrapper.StructType;
            if (value is FStructFallback nested)
            {
                Fields(nested.Properties, name + ".");
                return;
            }
            w.Write(name);
            w.Write(index);
            switch (value)
            {
                case FVector v: w.Write((byte)8); w.Write(v.X); w.Write(v.Y); w.Write(v.Z); break;
                case FRotator rot: w.Write((byte)8); w.Write(rot.Pitch); w.Write(rot.Yaw); w.Write(rot.Roll); break;
                case float f: w.Write((byte)1); w.Write(f); break;
                case bool b: w.Write((byte)2); w.Write(b); break;
                case byte b: w.Write((byte)3); w.Write((int)b); break;
                case int i: w.Write((byte)3); w.Write(i); break;
                case FLinearColor c:
                    w.Write((byte)4); w.Write(c.R); w.Write(c.G); w.Write(c.B); w.Write(c.A); break;
                case FColor c:
                    w.Write((byte)5); w.Write(c.R); w.Write(c.G); w.Write(c.B); w.Write(c.A); break;
                case FPackageIndex link: w.Write((byte)6); Link(w, link); break;
                case FName n: w.Write((byte)7); w.Write(n.Text); break;
                case FGuid id: w.Write((byte)7); w.Write(id.ToString()); break;
                case FVector4 v:
                    w.Write((byte)4); w.Write(v.X); w.Write(v.Y); w.Write(v.Z); w.Write(v.W); break;
                default: w.Write((byte)0); w.Write(value?.GetType().Name ?? "null"); break;
            }
        }
        Fields(properties, "");
    }
}
