using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using CUE4Parse.FileProvider.Objects;
using CUE4Parse.UE4.Assets;
using CUE4Parse.UE4.Assets.Exports.Component.StaticMesh;
using CUE4Parse.UE4.Assets.Exports.Material;
using CUE4Parse.UE4.IO.Objects;
using CUE4Parse.UE4.Objects.Engine;
using CUE4Parse.UE4.Objects.UObject;

namespace Unweave;

public static unsafe partial class Bridge
{
    [StructLayout(LayoutKind.Sequential)]
    public struct ReadResult
    {
        public PathView File, Name, Container, Object, Type, Field, Target, TargetType, TargetContainer;
        public ulong Id;
        public int HasId, Exports, Imports, Index, Properties, TargetIndex;
    }

    private static ResolvedObject SelectExport(IPackage package, string suffix)
    {
        // GetExportIndex compares leaf names only. Check the outer chain before
        // forcing any lazy object, including for a requested top-level export.
        string leaf = suffix[(suffix.AsSpan().LastIndexOfAny('.', ':') + 1)..];
        ResolvedObject? match = null;
        for (int i = 0; i < package.ExportMapLength; i++)
        {
            var candidate = package.ResolvePackageIndex(new FPackageIndex(package, i + 1));
            if (candidate == null || !candidate.Name.Text.Equals(leaf, StringComparison.OrdinalIgnoreCase)
                || !candidate.GetPathName(false).Equals(suffix, StringComparison.OrdinalIgnoreCase))
                continue;
            if (match != null) throw new InvalidDataException("Ambiguous export path");
            match = candidate;
        }
        return match ?? throw new InvalidDataException(
            $"No matching {(suffix.Contains(':') ? "subobject" : "export")} in {package.Name}");
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int Read(nint session, PathView* input, int resultSize, nint context,
        delegate* unmanaged[Cdecl]<nint, ReadResult*, int> receive, byte* error, int size)
    {
        string path = "", stage = "parsing path";
        try
        {
            if (resultSize != sizeof(ReadResult)) throw new InvalidDataException("Bridge read ABI mismatch");
            var provider = (CookProvider)GCHandle.FromIntPtr(session).Target!;
            path = input->ToString();
            bool physical = !path.StartsWith('/');
            int dot = physical ? -1 : path.IndexOf('.', path.LastIndexOf('/') + 1);
            string key = dot < 0 ? path : path[..dot];
            if (key.EndsWith('/') || key.Contains(':') || dot == path.Length - 1 ||
                (physical && !path.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase)
                          && !path.EndsWith(".umap", StringComparison.OrdinalIgnoreCase)))
                throw new ArgumentException("Expected a mounted filename or /Root/Package[.Export[:Child.Nested]]");

            if (!physical)
            {
                stage = "loading virtual paths";
                provider.EnsureVirtualPaths();
            }
            stage = "finding package";
            GameFile? file;
            if (!(physical ? provider.Files.TryGetValue(key, out file) : provider.TryGetGameFile(key, out file)))
                throw new FileNotFoundException("Package not found in mounted containers");
            stage = "loading package";
            var package = provider.LoadPackage(file);
            var row = new ReadResult {
                Exports = package.ExportMapLength, Imports = package.ImportMapLength,
                Index = -1, TargetIndex = -1
            };
            if (file is FIoStoreEntry io)
            {
                row.Id = io.ChunkId.ChunkId;
                row.HasId = 1;
            }

            string objectPath = "", type = "", field = "";
            ResolvedObject? target = null;
            if (dot >= 0)
            {
                stage = "selecting export";
                var selected = SelectExport(package, path[(dot + 1)..]);
                stage = "deserializing export (check cook and usmap)";
                var obj = package.GetExport(selected.ExportIndex)
                    ?? throw new InvalidDataException("Missing export data");
                row.Index = selected.ExportIndex;
                row.Properties = obj.Properties.Count;
                objectPath = selected.GetPathName();
                type = obj.ExportType;
                (string name, FPackageIndex? link) = obj switch
                {
                    UMaterialInstance instance => ("Parent", instance.Parent),
                    UWorld world => ("PersistentLevel", world.PersistentLevel),
                    UStaticMeshComponent component => ("StaticMesh", component.GetStaticMesh()),
                    _ => ("", null)
                };
                if (link is { IsNull: false })
                {
                    stage = $"resolving {name} index {link.Index}";
                    target = link.ResolvedObject;
                    if (target == null || target.ExportIndex < 0)
                        throw new InvalidDataException("Unresolved reference. Check mounted dependencies");
                    field = name;
                    row.TargetIndex = target.ExportIndex;
                }
            }

            stage = "returning result";
            Send(context, receive, row, file, package, objectPath, type, field, target);
            return 0;
        }
        catch (Exception e)
        {
            Error(error, size, $"{stage} '{path}': {e.GetBaseException().Message}");
            return -1;
        }
    }

    // The callback copies all views while their single UTF-8 buffer is pinned.
    private static void Send(nint context, delegate* unmanaged[Cdecl]<nint, ReadResult*, int> receive,
        ReadResult row, GameFile file, IPackage package, string objectPath, string type,
        string field, ResolvedObject? target)
    {
        string container = package.ArchiveName ?? "";
        string targetPath = target?.GetPathName() ?? "";
        string targetType = target?.Class?.Name.Text ?? "";
        string origin = target?.Package.ArchiveName ?? "";
        int chars = checked(file.Path.Length + package.Name.Length + container.Length +
            objectPath.Length + type.Length + field.Length + targetPath.Length + targetType.Length + origin.Length);
        var bytes = new byte[Encoding.UTF8.GetMaxByteCount(chars)];
        fixed (byte* data = bytes)
        {
            int used = 0;
            PathView Put(string value, byte* start)
            {
                int offset = used;
                used += Encoding.UTF8.GetBytes(value, bytes.AsSpan(offset));
                return new PathView { Data = start + offset, Length = used - offset };
            }
            row.File = Put(file.Path, data);
            row.Name = Put(package.Name, data);
            row.Container = Put(container, data);
            row.Object = Put(objectPath, data);
            row.Type = Put(type, data);
            row.Field = Put(field, data);
            row.Target = Put(targetPath, data);
            row.TargetType = Put(targetType, data);
            row.TargetContainer = Put(origin, data);
            if (receive(context, &row) != 0) throw new InvalidDataException("Native caller rejected read result");
        }
    }
}
