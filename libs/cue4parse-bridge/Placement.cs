using System.Runtime.CompilerServices;
using CUE4Parse.UE4.Assets.Exports.Component.StaticMesh;
using CUE4Parse.UE4.Assets.Exports.Component.SplineMesh;
using CUE4Parse.UE4.Objects.Core.Math;
using CUE4Parse.UE4.Objects.UObject;

namespace Unweave;

public static unsafe partial class Bridge
{
    // TransformData has already decomposed this matrix, losing any shear.
    [UnsafeAccessor(UnsafeAccessorKind.Field, Name = "Transform")]
    private static extern ref readonly FMatrix SourceMatrix(FInstancedStaticMeshInstanceData value);

    // Resolve each property independently. A present null or empty array
    // overrides its archetype just as a populated tag does.
    private static UStaticMeshComponent? PropertyOwner(UStaticMeshComponent mesh, string name)
    {
        for (int depth = 0; ; ++depth)
        {
            foreach (var tag in mesh.Properties)
                if (tag.Name.Text.Equals(name, StringComparison.OrdinalIgnoreCase)) return mesh;
            if (mesh.Template?.Object?.Value is not UStaticMeshComponent parent) return null;
            if (depth >= 64) throw new InvalidDataException($"Invalid template chain for {name}");
            mesh = parent;
        }
    }

    private static FPackageIndex? MeshIndex(UStaticMeshComponent mesh) =>
        PropertyOwner(mesh, "StaticMesh")?.GetStaticMesh();

    private struct Cluster
    {
        public FVector Min, Max;
        public int FirstChild, LastChild, FirstInstance, LastInstance;
        public FVector MinScale, MaxScale;
        public int HasScale;
    }

    private static void ReadPlacement(UStaticMeshComponent mesh, SceneRow component, LevelBatch batch)
    {
        void Issue(string message) => batch.Add(new SceneRow { Kind = SceneKind.MeshIssue }, message);
        void Reference(SceneKind kind, FPackageIndex? index, int slot)
        {
            var row = new SceneRow { Kind = kind, Index = -1, Slot = slot, Link = index?.Index ?? 0 };
            if (index is { IsNull: false })
            {
                var target = index.ResolvedObject;
                if (target is { ExportIndex: >= 0 })
                {
                    row.Index = target.ExportIndex;
                    batch.Add(row, target.GetPathName(), target.Class?.Name.Text ?? "", target.Package.ArchiveName ?? "");
                    return;
                }
            }
            batch.Add(row, "");
            if (row.Link != 0) Issue($"Unresolved {kind} index {row.Link}, slot {slot}");
        }

        int kind = mesh switch {
            UHierarchicalInstancedStaticMeshComponent => 2,
            UInstancedStaticMeshComponent => 1,
            USplineMeshComponent => 3,
            _ => 0
        };
        var meshOwner = PropertyOwner(mesh, "StaticMesh");
        Reference(SceneKind.Mesh, meshOwner?.GetStaticMesh(), kind);
        try
        {
            if (kind == 3) Issue("Spline deformation unavailable");
            if (PropertyOwner(mesh, "BodyInstance")?.BodyInstance is { } state)
                batch.Add(new SceneRow { Kind = SceneKind.Body }, state.CollisionEnabled.ToString(),
                    state.ObjectType.ToString(), state.CollisionProfileName?.Text ?? "");
            var overrideOwner = PropertyOwner(mesh, "OverrideMaterials");
            string TemplatePath(UStaticMeshComponent? owner) =>
                owner == null || ReferenceEquals(owner, mesh) ? "" : owner.GetPathName();
            batch.Add(new SceneRow {
                Kind = SceneKind.Sources, Index = meshOwner == null ? 0 : 1,
                Slot = overrideOwner == null ? 0 : 1
            }, TemplatePath(meshOwner), TemplatePath(overrideOwner));
            int Flag(string name) => PropertyOwner(mesh, name) is { } owner
                ? (owner.Get<bool>(name) ? 1 : 0) : -1;
            var visibility = new SceneRow {
                Kind = SceneKind.Visibility, Index = Flag("bVisible"), Slot = Flag("bHiddenInGame"),
                Link = Flag("bRenderInMainPass")
            };
            if (visibility.Index >= 0 || visibility.Slot >= 0 || visibility.Link >= 0)
                batch.Add(visibility, "");
            if (overrideOwner != null)
                for (int i = 0; i < overrideOwner.OverrideMaterials.Length; ++i)
                    Reference(SceneKind.MaterialOverride, overrideOwner.OverrideMaterials[i], i);
            foreach (var lod in mesh.LODData ?? [])
            {
                batch.Add(new SceneRow { Kind = SceneKind.Lod }, lod.MapBuildDataId.ToString());
                if (lod.OverrideVertexColors?.Data is { Length: > 0 } colors)
                    colors.CopyTo(batch.Payload<FColor>(new SceneRow { Kind = SceneKind.Colors }, colors.Length));
                if (lod.PaintedVertices is { Length: > 0 } painted)
                    painted.CopyTo(batch.Payload<FPaintedVertex>(new SceneRow { Kind = SceneKind.Painted }, painted.Length));
            }
            if (mesh is not UInstancedStaticMeshComponent ism) return;
            var settings = new SceneRow { Kind = SceneKind.Cull };
            if (PropertyOwner(ism, "InstanceStartCullDistance") is UInstancedStaticMeshComponent start)
            {
                settings.Index = start.InstanceStartCullDistance;
                settings.Link |= 1;
            }
            if (PropertyOwner(ism, "InstanceEndCullDistance") is UInstancedStaticMeshComponent end)
            {
                settings.Slot = end.InstanceEndCullDistance;
                settings.Link |= 2;
            }
            if (settings.Link != 0) batch.Add(settings, "");
            var source = ism;
            // A serialized empty array is distinct from omitted inherited data.
            for (int depth = 0; source.PerInstanceSMData == null; ++depth)
            {
                if (depth > 64 || source.Template?.Object?.Value is not UInstancedStaticMeshComponent parent)
                {
                    Issue("Instance data unavailable");
                    return;
                }
                source = parent;
            }
            var instances = source.PerInstanceSMData;
            int stride = source.GetOrDefault("NumCustomDataFloats", -1);
            var metadata = new SceneRow { Kind = SceneKind.Custom, Slot = stride };
            if (source.TryGetValue(out int seed, "InstancingRandomSeed"))
            {
                metadata.Index = seed;
                metadata.Link = 1;
            }
            batch.Add(metadata, source.GetPathName());
            if (source.PerInstanceSMCustomData is { Length: > 0 } custom)
                custom.CopyTo(batch.Payload<float>(new SceneRow { Kind = SceneKind.Custom }, custom.Length));
            if (source is UHierarchicalInstancedStaticMeshComponent hism)
            {
                if (hism.TryGetValue(out int built, "NumBuiltInstances"))
                    batch.Add(new SceneRow { Kind = SceneKind.Built, Index = built }, "");
                if (hism.SortedInstances is { Length: > 0 } sorted)
                    sorted.CopyTo(batch.Payload<int>(new SceneRow { Kind = SceneKind.Sorted }, sorted.Length));
                if (hism.ClusterTree is { Length: > 0 } nodes) ReadClusters(batch, nodes);
            }
            if (source.GetOrDefault<int[]>("InstanceReorderTable") is { Length: > 0 } reorder)
                reorder.CopyTo(batch.Payload<int>(new SceneRow { Kind = SceneKind.Reorder }, reorder.Length));
            if ((source.PerInstanceSMCustomData?.Length ?? 0) != (long)instances.Length * Math.Max(0, stride))
                Issue("Instance custom data length disagrees with instance count and stride");
            if (instances.Length == 0) return;
            var world = component.Flags.HasFlag(Channels.World) ? component.World.Transform.ToMatrixWithScale() : null;
            var data = batch.Payload<float>(new SceneRow { Kind = SceneKind.Instances }, checked(16 * (instances.Length + 1)));
            if (world != null) Write(data, world);
            else data[..16].Clear();
            for (int i = 0; i < instances.Length; ++i)
                Write(data[((i + 1) * 16)..], SourceMatrix(instances[i]));
        }
        catch (Exception e) when (e is not BatchRejected) { Issue(e.GetBaseException().Message); }
    }

    private static void ReadClusters(LevelBatch batch, FClusterNode_DEPRECATED[] nodes)
    {
        var clusters = batch.Payload<Cluster>(new SceneRow { Kind = SceneKind.Clusters }, nodes.Length);
        for (int i = 0; i < nodes.Length; ++i)
        {
            var node = nodes[i];
            var cluster = new Cluster {
                Min = node.BoundMin, Max = node.BoundMax,
                FirstChild = node.FirstChild, LastChild = node.LastChild,
                FirstInstance = node.FirstInstance, LastInstance = node.LastInstance
            };
            if (node is FClusterNode scaled)
            {
                cluster.MinScale = scaled.MinInstanceScale;
                cluster.MaxScale = scaled.MaxInstanceScale;
                cluster.HasScale = 1;
            }
            clusters[i] = cluster;
        }
    }

    private static void Write(Span<float> dst, FMatrix m)
    {
        dst[0] = m.M00; dst[1] = m.M01; dst[2] = m.M02; dst[3] = m.M03;
        dst[4] = m.M10; dst[5] = m.M11; dst[6] = m.M12; dst[7] = m.M13;
        dst[8] = m.M20; dst[9] = m.M21; dst[10] = m.M22; dst[11] = m.M23;
        dst[12] = m.M30; dst[13] = m.M31; dst[14] = m.M32; dst[15] = m.M33;
    }
}
