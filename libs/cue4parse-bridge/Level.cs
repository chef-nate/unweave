using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using CUE4Parse.UE4.Assets;
using CUE4Parse.UE4.Assets.Exports;
using CUE4Parse.UE4.Assets.Exports.Actor;
using CUE4Parse.UE4.Assets.Exports.Component;
using CUE4Parse.UE4.Assets.Exports.Component.SkeletalMesh;
using CUE4Parse.UE4.Assets.Exports.Component.StaticMesh;
using CUE4Parse.UE4.Assets.Exports.StaticMesh;
using CUE4Parse.UE4.Objects.Core.Math;
using CUE4Parse.UE4.Objects.Engine;
using CUE4Parse.UE4.Objects.UObject;

namespace Unweave;

public static unsafe partial class Bridge
{
    [StructLayout(LayoutKind.Sequential)]
    public struct Pose
    {
        public float X, Y, Z, Qx, Qy, Qz, Qw, Sx, Sy, Sz;

        public Pose(FTransform t)
        {
            (X, Y, Z) = (t.Translation.X, t.Translation.Y, t.Translation.Z);
            (Qx, Qy, Qz, Qw) = (t.Rotation.X, t.Rotation.Y, t.Rotation.Z, t.Rotation.W);
            (Sx, Sy, Sz) = (t.Scale3D.X, t.Scale3D.Y, t.Scale3D.Z);
        }

        public FTransform Transform => new(new FQuat(Qx, Qy, Qz, Qw), new FVector(X, Y, Z), new FVector(Sx, Sy, Sz));
    }

    public enum SceneKind
    {
        World, Level, Stream, Actor, Component, Primitive, Issue, Mesh, MaterialOverride, Instances,
        Custom, Sorted, Reorder, Lod, Colors, Painted, MeshIssue, Sources, Cull, Built,
        Clusters, Visibility, Registry, Environment, Body
    }
    [Flags]
    public enum Channels { Location = 1, Rotation = 2, Scale = 4, Relative = 8, World = 16 }

    [StructLayout(LayoutKind.Sequential)]
    public struct SceneRow
    {
        public Pose Relative, World;
        public SceneKind Kind;
        public int Index, Slot, Link;
        public Channels Flags;
        public int PathSize, TypeSize, ExtraSize;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Coverage
    {
        public int ActorSlots, NullActors, DuplicateActors, StreamSlots, NullStreams, NonComponents;
    }

    private sealed class BatchRejected() : Exception("Native caller rejected level batch");

    private sealed class LevelBatch(nint context,
        delegate* unmanaged[Cdecl]<nint, byte*, int, SceneRow*, int, int> receive)
    {
        private readonly SceneRow[] rows = new SceneRow[256];
        private byte[] bytes = new byte[64 * 1024];
        private int count, used;

        public void Flush()
        {
            if (count == 0) return;
            fixed (byte* data = bytes)
            fixed (SceneRow* records = rows)
                if (receive(context, data, used, records, count) != 0)
                    throw new BatchRejected();
            used = count = 0;
        }

        private int Put(string s)
        {
            int n = Encoding.UTF8.GetBytes(s, bytes.AsSpan(used));
            used += n;
            return n;
        }

        public void Add(SceneRow row, string path, string type = "", string extra = "")
        {
            int capacity = Encoding.UTF8.GetMaxByteCount(checked(path.Length + type.Length + extra.Length));
            if (count == rows.Length || capacity > bytes.Length - used) Flush();
            if (capacity > bytes.Length) bytes = new byte[capacity];
            row.PathSize = Put(path);
            row.TypeSize = Put(type);
            row.ExtraSize = Put(extra);
            rows[count++] = row;
        }

        public Span<T> Payload<T>(SceneRow row, int length) where T : unmanaged
        {
            int size = checked(length * sizeof(T));
            if (count == rows.Length || size > bytes.Length - used) Flush();
            if (size > bytes.Length) bytes = new byte[size];
            row.ExtraSize = size;
            rows[count++] = row;
            used += size;
            return MemoryMarshal.Cast<byte, T>(bytes.AsSpan(used - size, size));
        }

        public void Issue(string message) => Add(new SceneRow { Kind = SceneKind.Issue }, message);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int ReadLevel(nint session, PathView* input, Pose* placement, int rowSize,
        Coverage* counts, int coverageSize,
        nint context, delegate* unmanaged[Cdecl]<nint, byte*, int, SceneRow*, int, int> receive,
        byte* error, int size)
    {
        string path = "";
        try
        {
            if (sizeof(Cluster) != 68 || sizeof(FColor) != 4 || sizeof(FPaintedVertex) != 32 ||
                rowSize != sizeof(SceneRow) || coverageSize != sizeof(Coverage))
                throw new InvalidDataException("Bridge level ABI mismatch");
            path = input->ToString();
            int dot = path.LastIndexOf('.');
            if (!path.StartsWith('/') || dot <= path.LastIndexOf('/') || path.Contains(':'))
                throw new ArgumentException("Expected /Root/Package.World");
            var provider = (CookProvider)GCHandle.FromIntPtr(session).Target!;
            provider.EnsureVirtualPaths();
            var package = provider.LoadPackage(path[..dot]);
            var selected = SelectExport(package, path[(dot + 1)..]);
            if (selected.Object?.Value is not UWorld world)
                throw new InvalidDataException("Expected a World export");
            var persistent = world.PersistentLevel.ResolvedObject;
            if (persistent?.Package != package || persistent.Object?.Value is not ULevel level)
                throw new InvalidDataException("Missing local persistent level");

            var batch = new LevelBatch(context, receive);
            batch.Add(new SceneRow { Kind = SceneKind.World, Index = selected.ExportIndex },
                selected.GetPathName(), world.ExportType, package.ArchiveName ?? "");
            batch.Add(new SceneRow { Kind = SceneKind.Level, Index = persistent.ExportIndex },
                persistent.GetPathName(), level.ExportType);
            try { Lighting(batch, level.GetOrDefault<FPackageIndex>("MapBuildData")); }
            catch (Exception e) when (e is not BatchRejected) { batch.Issue($"Build data: {e.GetBaseException().Message}"); }
            ReadStreams(world, placement->Transform, batch, counts);
            ReadActors(package, level, persistent.ExportIndex, placement->Transform, batch, counts);
            batch.Flush();
            return 0;
        }
        catch (Exception e)
        {
            Error(error, size, $"Reading world '{path}': {e.GetBaseException().Message}");
            return -1;
        }
    }

    private static void ReadStreams(UWorld world, FTransform placement, LevelBatch batch, Coverage* counts)
    {
        var streams = world.StreamingLevels ?? [];
        counts->StreamSlots = streams.Length;
        for (int i = 0; i < streams.Length; i++)
        {
            if (streams[i].IsNull) { counts->NullStreams++; continue; }
            try
            {
                var source = streams[i].ResolvedObject;
                if (source?.Package != world.Owner || source?.Object?.Value is not ULevelStreaming stream)
                    throw new InvalidDataException("Missing streaming level");
                var target = stream.WorldAsset?.AssetPathName.Text;
                if (string.IsNullOrEmpty(target) || target == "None") target = stream.PackageName?.Text;
                if (string.IsNullOrEmpty(target) || target == "None")
                    throw new InvalidDataException("Missing WorldAsset and PackageName");
                if (!target.Contains('.')) target += "." + target[(target.LastIndexOf('/') + 1)..];
                var relative = stream.LevelTransform ?? FTransform.Identity;
                batch.Add(new SceneRow { Kind = SceneKind.Stream, Slot = i, Index = source.ExportIndex,
                    Relative = new(relative), World = new(relative * placement) },
                    source.GetPathName(), stream.ExportType, target);
            }
            catch (Exception e) when (e is not BatchRejected) { batch.Issue($"Stream {i}: {e.GetBaseException().Message}"); }
        }
    }

    private static int LocalIndex(IPackage package, FPackageIndex? index)
    {
        if (index == null || index.IsNull) return -1;
        var source = index.ResolvedObject;
        if (source?.Package != package || source.ExportIndex < 0)
            throw new InvalidDataException($"Expected local export for index {index.Index}");
        return source.ExportIndex;
    }

    private static void ReadActors(IPackage package, ULevel level, int levelIndex, FTransform placement, LevelBatch batch, Coverage* counts)
    {
        counts->ActorSlots = level.Actors.Length;
        var actors = new Dictionary<int, int>(level.Actors.Length);
        for (int slot = 0; slot < level.Actors.Length; slot++)
        {
            try
            {
                int index = LocalIndex(package, level.Actors[slot]);
                if (index < 0) counts->NullActors++;
                else if (!actors.TryAdd(index, slot)) counts->DuplicateActors++;
            }
            catch (Exception e) { batch.Issue($"Actor slot {slot}: {e.GetBaseException().Message}"); }
        }

        // ULevel owns BSP model components directly. Other components may have
        // intermediate outers (e.g. a debug component nested in a gameplay component).
        var models = new HashSet<int>();
        foreach (var model in level.ModelComponents)
        {
            try
            {
                int index = LocalIndex(package, model);
                if (index < 0 || !models.Add(index))
                    batch.Issue($"Invalid or duplicate level model component index {model.Index}");
            }
            catch (Exception e) when (e is not BatchRejected)
            {
                batch.Issue($"Level model component: {e.GetBaseException().Message}");
            }
        }
        var components = new List<(ResolvedObject Source, int Owner)>(actors.Count);
        var singleSpatial = new Dictionary<int, ResolvedObject?>(actors.Count);
        for (int i = 0; i < package.ExportMapLength; i++)
        {
            if (actors.ContainsKey(i)) continue;
            try
            {
                var source = package.ResolvePackageIndex(new FPackageIndex(package, i + 1))
                    ?? throw new InvalidDataException("Missing export metadata");
                var type = source.GetObjectType();
                if (!typeof(UActorComponent).IsAssignableFrom(type))
                {
                    var outer = source.Outer;
                    if (models.Contains(i) || type == null)
                        batch.Issue($"Unsupported export {source.GetPathName()}");
                    else if (outer?.Package == package && actors.ContainsKey(outer.ExportIndex))
                        counts->NonComponents++;
                    else if (typeof(AActor).IsAssignableFrom(type) && outer?.Package == package &&
                             outer.ExportIndex == levelIndex)
                        batch.Issue($"Actor absent from level slots: {source.GetPathName()}");
                    continue;
                }
                int owner = -1;
                if (!models.Contains(i))
                {
                    var parent = source.Outer;
                    int depth = 0;
                    while (parent?.Package == package && parent.ExportIndex >= 0 &&
                           !actors.ContainsKey(parent.ExportIndex))
                    {
                        if (++depth > package.ExportMapLength) throw new InvalidDataException("Outer cycle");
                        parent = parent.Outer;
                    }
                    if (parent?.Package != package || parent.ExportIndex < 0)
                        throw new InvalidDataException($"No level actor owns {source.GetPathName()}");
                    owner = parent.ExportIndex;
                    if (typeof(USceneComponent).IsAssignableFrom(type) && !singleSpatial.TryAdd(owner, source))
                        singleSpatial[owner] = null;
                }
                components.Add((source, owner));
            }
            catch (Exception e) when (e is not BatchRejected) { batch.Issue($"Export {i}: {e.GetBaseException().Message}"); }
        }

        var roots = new HashSet<int>();
        foreach (var (index, slot) in actors)
        {
            var source = level.Actors[slot]!.ResolvedObject!;
            int root = -1;
            try
            {
                if (!typeof(AActor).IsAssignableFrom(source.GetObjectType()))
                    batch.Issue($"Unsupported actor representation {source.GetPathName()}");
                if (source.Class?.Name.Text == "PostProcessVolume" && source.Object?.Value is { } volume)
                    EnvironmentFields(batch, volume, index);
                root = ActorRoot(package, source, singleSpatial.GetValueOrDefault(index));
                if (root >= 0)
                {
                    if (!singleSpatial.ContainsKey(index) || package.GetExport(root) is not USceneComponent)
                        batch.Issue($"Invalid root export {root} for {source.GetPathName()}");
                    roots.Add(root);
                }
            }
            catch (Exception e) when (e is not BatchRejected)
            {
                batch.Issue($"Actor slot {slot} root: {e.GetBaseException().Message}");
            }
            batch.Add(new SceneRow { Kind = SceneKind.Actor, Index = index, Slot = slot, Link = root },
                source.GetPathName(), source.Class?.Name.Text ?? "");
        }

        var transforms = new Dictionary<int, FTransform>(components.Count);
        var visiting = new HashSet<int>();
        foreach (var (source, owner) in components)
        {
            int i = source.ExportIndex;
            try
            {
                var component = source.Object!.Value;
                var row = new SceneRow { Kind = SceneKind.Component, Index = i, Slot = owner, Link = -1 };
                string socket = "";
                if (component is USceneComponent spatial)
                {
                    var relative = Relative(spatial);
                    row.Flags = Absolute(spatial) | Channels.Relative;
                    row.Relative = new(relative);
                    socket = SocketName(spatial);
                    try
                    {
                        row.Link = LocalIndex(package, spatial.AttachParent);
                        row.World = new(Resolve(i, row.Link, relative, socket, row.Flags));
                        row.Flags |= Channels.World;
                    }
                    catch (Exception e) when (e is not BatchRejected) { batch.Issue($"{source.GetPathName()}: {e.GetBaseException().Message}"); }
                }
                batch.Add(row, source.GetPathName(), component.ExportType, socket);
                if (component.ExportType is "DirectionalLightComponent" or "PointLightComponent" or
                    "SpotLightComponent" or "SkyLightComponent" or "RectLightComponent" or
                    "ExponentialHeightFogComponent" or "SkyAtmosphereComponent" or "PostProcessComponent")
                    EnvironmentFields(batch, component, i);
                if (component is UPrimitiveComponent shape && shape is UBoxComponent or USphereComponent or UCapsuleComponent)
                {
                    var primitive = new SceneRow { Kind = SceneKind.Primitive,
                        Index = shape is UBoxComponent ? 0 : shape is USphereComponent ? 1 : 2 };
                    if (shape.TryGetValue(out FVector extent, "BoxExtent"))
                    {
                        primitive.Slot |= 1;
                        (primitive.Relative.X, primitive.Relative.Y, primitive.Relative.Z) = (extent.X, extent.Y, extent.Z);
                    }
                    if (shape.TryGetValue(out primitive.Relative.Sx, shape is USphereComponent ? "SphereRadius" : "CapsuleRadius"))
                        primitive.Slot |= 2;
                    if (shape.TryGetValue(out primitive.Relative.Sy, "CapsuleHalfHeight"))
                        primitive.Slot |= 4;
                    var state = shape.BodyInstance;
                    batch.Add(primitive, state?.CollisionEnabled.ToString() ?? "",
                        state?.ObjectType.ToString() ?? "", state?.CollisionProfileName?.Text ?? "");
                }
                if (component is UStaticMeshComponent mesh)
                    ReadPlacement(mesh, row, batch);
            }
            catch (Exception e) when (e is not BatchRejected) { batch.Issue($"Component {i}: {e.GetBaseException().Message}"); }
        }

        FTransform Resolve(int index, int parentIndex, FTransform local, string socket, Channels absolute)
        {
            if (transforms.TryGetValue(index, out var cached)) return cached;
            if (!visiting.Add(index)) throw new InvalidDataException("Attachment cycle");
            try
            {
                if (parentIndex < 0)
                {
                    // FLevelUtils::ApplyLevelTransform updates the channels independently.
                    if (roots.Contains(index) || models.Contains(index))
                        local = new FTransform(placement.TransformRotation(local.Rotation),
                            placement.TransformPosition(local.Translation), placement.Scale3D * local.Scale3D);
                    return transforms[index] = local;
                }
                if (package.GetExport(parentIndex) is not USceneComponent parent)
                    throw new InvalidDataException($"Invalid attachment parent {parentIndex}");
                if (!transforms.TryGetValue(parentIndex, out var frame))
                    frame = Resolve(parentIndex, LocalIndex(package, parent.AttachParent),
                        Relative(parent), SocketName(parent), Absolute(parent));
                if (socket.Length != 0) frame = Socket(parent, socket) * frame;
                var result = local * frame;
                if (absolute.HasFlag(Channels.Location)) result.Translation = local.Translation;
                if (absolute.HasFlag(Channels.Rotation)) result.Rotation = local.Rotation;
                if (absolute.HasFlag(Channels.Scale)) result.Scale3D = local.Scale3D;
                return transforms[index] = result;
            }
            finally { visiting.Remove(index); }
        }
    }

    private static int ActorRoot(IPackage package, ResolvedObject actor, ResolvedObject? onlySpatial)
    {
        // SCS creates this default root only when the actor lacks another root.
        // Avoid expanding unrelated actor properties (hundreds of MB for AI caches).
        if (onlySpatial?.Name.Text == "DefaultSceneRoot" && onlySpatial.Outer?.ExportIndex == actor.ExportIndex &&
            onlySpatial.Object?.Value is USceneComponent root && root.AttachParent is not { IsNull: false } &&
            root.Template?.Name.Text == "DefaultSceneRoot_GEN_VARIABLE" &&
            root.GetOrDefault<FName?>("CreationMethod")?.Text == "EComponentCreationMethod::SimpleConstructionScript")
            return onlySpatial.ExportIndex;
        return LocalIndex(package, actor.Object!.Value.GetOrDefault<FPackageIndex>("RootComponent"));
    }

    private static Channels Absolute(USceneComponent c) =>
        (c.GetOrDefault<bool>("bAbsoluteLocation") ? Channels.Location : 0) |
        (c.GetOrDefault<bool>("bAbsoluteRotation") ? Channels.Rotation : 0) |
        (c.GetOrDefault<bool>("bAbsoluteScale") ? Channels.Scale : 0);

    private static string SocketName(USceneComponent c)
    {
        var name = c.GetOrDefault<FName?>("AttachSocketName")?.Text;
        return name is null or "None" ? "" : name;
    }

    private static FTransform Socket(USceneComponent parent, string name)
    {
        if (parent is USkinnedMeshComponent)
            throw new InvalidDataException($"Skeletal socket or bone '{name}' requires a pose");
        if (parent is UStaticMeshComponent component &&
            MeshIndex(component)?.ResolvedObject?.Object?.Value is UStaticMesh mesh)
            foreach (var index in mesh.Sockets ?? [])
                if (index.ResolvedObject?.Object?.Value is UStaticMeshSocket socket &&
                    socket.SocketName.Text.Equals(name, StringComparison.OrdinalIgnoreCase))
                    return new FTransform(socket.RelativeRotation, socket.RelativeLocation, socket.RelativeScale);
        throw new InvalidDataException($"Unresolved socket '{name}'");
    }

    private static FTransform Relative(USceneComponent component)
    {
        FVector? location = null, scale = null;
        FRotator? rotation = null;
        HashSet<UObject>? seen = null;
        for (var c = component; c != null; c = c.Template?.Object?.Value as USceneComponent)
        {
            if (location == null && c.TryGetValue(out FVector p, "RelativeLocation")) location = p;
            if (rotation == null && c.TryGetValue(out FRotator r, "RelativeRotation")) rotation = r;
            if (scale == null && c.TryGetValue(out FVector s, "RelativeScale3D")) scale = s;
            if (c.Template == null || (location != null && rotation != null && scale != null)) break;
            seen ??= new(ReferenceEqualityComparer.Instance);
            if (!seen.Add(c)) throw new InvalidDataException("Component template cycle");
        }
        return new FTransform(rotation ?? FRotator.ZeroRotator, location ?? FVector.ZeroVector, scale ?? FVector.OneVector);
    }
}
