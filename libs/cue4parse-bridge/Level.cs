using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using CUE4Parse.UE4.Assets;
using CUE4Parse.UE4.Assets.Exports;
using CUE4Parse.UE4.Assets.Exports.Component;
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

    public enum SceneKind { World, Level, Stream, Actor, Component, Issue }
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

        public void Issue(string message) => Add(new SceneRow { Kind = SceneKind.Issue }, message);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int ReadLevel(nint session, PathView* input, Pose* placement, int rowSize,
        nint context, delegate* unmanaged[Cdecl]<nint, byte*, int, SceneRow*, int, int> receive,
        byte* error, int size)
    {
        string path = "";
        try
        {
            if (rowSize != sizeof(SceneRow)) throw new InvalidDataException("Bridge level ABI mismatch");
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
            ReadStreams(world, placement->Transform, batch);
            ReadActors(package, level, placement->Transform, batch);
            batch.Flush();
            return 0;
        }
        catch (Exception e)
        {
            Error(error, size, $"Reading world '{path}': {e.GetBaseException().Message}");
            return -1;
        }
    }

    private static void ReadStreams(UWorld world, FTransform placement, LevelBatch batch)
    {
        var streams = world.StreamingLevels ?? [];
        for (int i = 0; i < streams.Length; i++)
        {
            if (streams[i].IsNull) continue;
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

    private static void ReadActors(IPackage package, ULevel level, FTransform placement, LevelBatch batch)
    {
        var actors = new HashSet<int>();
        var roots = new HashSet<int>();
        for (int i = 0; i < level.Actors.Length; i++)
        {
            try
            {
                int index = LocalIndex(package, level.Actors[i]);
                if (index < 0 || actors.Contains(index)) continue;
                var source = level.Actors[i]!.ResolvedObject!;
                var actor = source.Object!.Value;
                int root = LocalIndex(package, actor.GetOrDefault<FPackageIndex>("RootComponent"));
                actors.Add(index);
                if (root >= 0) roots.Add(root);
                batch.Add(new SceneRow { Kind = SceneKind.Actor, Index = index, Slot = i, Link = root },
                    source.GetPathName(), actor.ExportType);
            }
            catch (Exception e) when (e is not BatchRejected) { batch.Issue($"Actor slot {i}: {e.GetBaseException().Message}"); }
        }

        // Enumerate owned exports once. Following only AttachChildren misses detached components.
        var transforms = new Dictionary<int, FTransform>();
        var visiting = new HashSet<int>();
        for (int i = 0; i < package.ExportMapLength; i++)
        {
            var source = package.ResolvePackageIndex(new FPackageIndex(package, i + 1));
            try
            {
                if (source?.Outer is not { } outer || outer.Package != package ||
                    !actors.Contains(outer.ExportIndex)) continue;
                if (!typeof(UActorComponent).IsAssignableFrom(source.GetObjectType())) continue;
                var component = source.Object!.Value;
                var row = new SceneRow { Kind = SceneKind.Component, Index = i, Slot = outer.ExportIndex, Link = -1 };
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
                    return transforms[index] = roots.Contains(index) ? local * placement : local;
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
        if (parent is UStaticMeshComponent component &&
            component.GetStaticMesh().ResolvedObject?.Object?.Value is UStaticMesh mesh)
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
