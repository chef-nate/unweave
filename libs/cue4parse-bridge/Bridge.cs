using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using CUE4Parse.Compression;
using CUE4Parse.Encryption.Aes;
using CUE4Parse.FileProvider;
using CUE4Parse.FileProvider.Objects;
using CUE4Parse.MappingsProvider.Usmap;
using CUE4Parse.UE4.Assets;
using CUE4Parse.UE4.Assets.Exports.Texture;
using CUE4Parse.UE4.IO;
using CUE4Parse.UE4.IO.Objects;
using CUE4Parse.UE4.Objects.Core.Misc;
using CUE4Parse.UE4.Pak;
using CUE4Parse.UE4.Readers;
using CUE4Parse.UE4.Versions;

namespace Unweave;

public static unsafe partial class Bridge
{
    // The pinned IoStoreReader disposes its partitions but not the index archive.
    // Keep ownership of each TOC and any streams whose reader failed to construct.
    private sealed class CookProvider(string directory) : DefaultFileProvider(
        directory, SearchOption.TopDirectoryOnly,
        new VersionContainer(EGame.GAME_Valorant, ETexturePlatform.DesktopMobile),
        StringComparer.OrdinalIgnoreCase)
    {
        // Imports and direct requests use the same mounted file. Reuse live
        // packages without keeping their lazy export and dependency graphs alive.
        private readonly Dictionary<GameFile, WeakReference<IPackage>> packages =
            new(ReferenceEqualityComparer.Instance);

        public override IPackage LoadPackage(GameFile file)
        {
            if (packages.TryGetValue(file, out var weak) && weak.TryGetTarget(out var existing))
                return existing;
            var package = base.LoadPackage(file);
            if (weak == null) packages.Add(file, new(package));
            else weak.SetTarget(package);
            return package;
        }

        // Provider calls are serialized and each native callback copies its result.
        public MemoryStream MaterialBuffer { get; } = new();

        private bool virtualPathsLoaded;

        public void EnsureVirtualPaths()
        {
            if (virtualPathsLoaded) return;
            LoadVirtualPaths();
            virtualPathsLoaded = true;
        }

        private readonly List<FArchive> owned = [];

        private FArchive OpenArchive(string path)
        {
            var archive = new FRandomAccessFileStreamArchive(path, Versions);
            owned.Add(archive);
            return archive;
        }

        public override void RegisterVfs(string file)
        {
            // Use the stock readers directly so registration failures reach Open.
            if (file.EndsWith(".utoc", StringComparison.OrdinalIgnoreCase))
            {
                var toc = OpenArchive(file);
                int firstPartition = owned.Count;
                PostLoadReader(new IoStoreReader(toc, OpenArchive), isConcurrent: false);
                owned.RemoveRange(firstPartition, owned.Count - firstPartition);
            }
            else
            {
                PostLoadReader(new PakFileReader(OpenArchive(file)), isConcurrent: false);
                owned.RemoveAt(owned.Count - 1);
            }
        }

        public override void Dispose()
        {
            try { base.Dispose(); }
            finally
            {
                foreach (var archive in owned) archive.Dispose();
                owned.Clear();
                MaterialBuffer.Dispose();
            }
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct PathView
    {
        public byte* Data;
        public int Length;
        public override string ToString() => Length == 0 ? "" : Encoding.UTF8.GetString(Data, Length);
    }

    // Views point into the caller's pinned UTF-8 buffer for one callback.
    private ref struct TextBuffer(byte* start, int capacity)
    {
        private int used;

        public PathView Put(string value)
        {
            var dest = start + used;
            int length = Encoding.UTF8.GetBytes(value, new Span<byte>(dest, capacity - used));
            used += length;
            return new PathView { Data = dest, Length = length };
        }
    }

    private sealed class BatchRejected() : Exception("Native caller rejected data batch");

    public enum RowKind { Pak, IoStore, Container }

    [StructLayout(LayoutKind.Sequential)]
    public struct Row
    {
        public ulong PackageId;
        public int Length;
        public RowKind Kind;
    }

    private static string? oodlePath;
    private static string? zlibPath;

    private static void ConfigureCodecs(string oodle, string zlib)
    {
        // Native session operations are serialized. CUE4Parse codecs are process-wide.
        if ((oodlePath != null && oodlePath != oodle) || (zlibPath != null && zlibPath != zlib))
            throw new InvalidOperationException("Codec paths changed. Restart with the requested libraries.");
        if (oodlePath == null)
        {
            OodleHelper.Initialize(new OodleDotNet.Oodle(oodle));
            oodlePath = oodle;
        }
        if (zlibPath == null)
        {
            if (zlib.Length != 0) ZlibHelper.Initialize(new ZlibngDotNet.Zlibng(zlib));
            zlibPath = zlib;
        }
    }

    private static void Error(byte* buffer, int size, string message)
    {
        Encoding.UTF8.GetEncoder().Convert(message, new Span<byte>(buffer, size - 1),
            true, out _, out int written, out _);
        buffer[written] = 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static nint Open(PathView* paths, int viewSize, long* mountTicks, byte* error, int size)
    {
        DefaultFileProvider? provider = null;
        string stage = "initializing provider";
        try
        {
            if (viewSize != sizeof(PathView)) throw new InvalidDataException("Bridge path ABI mismatch");
            string directory = paths[0].ToString();
            stage = "reading AES key file";
            string key = File.ReadAllText(paths[1].ToString()).Trim();
            if (key.StartsWith("0x", StringComparison.OrdinalIgnoreCase)) key = key[2..];
            if (key.Length != 64 || !key.All(Uri.IsHexDigit))
                throw new InvalidDataException("Expected 64 hex digits with optional 0x prefix");
            var aes = new FAesKey(key);

            stage = "loading local codecs";
            ConfigureCodecs(paths[3].ToString(), paths[4].ToString());
            stage = "loading usmap mappings";
            var mappings = new FileUsmapTypeMappingsProvider(paths[2].ToString());
            if (mappings.MappingsForGame?.Types.Count is null or 0)
                throw new InvalidDataException("No mapped types in usmap");
            stage = "registering containers";
            provider = new CookProvider(directory);
            provider.MappingsContainer = mappings;
            provider.ReadShaderMaps = true;
            // Otherwise a failed Deserialize can return a partially populated object.
            CUE4Parse.Globals.FatalObjectSerializationErrors = true;
            provider.Initialize();
            if (!provider.UnloadedVfs.Any(r => r.Name.Equals("global.utoc", StringComparison.OrdinalIgnoreCase)))
                throw new InvalidDataException("Missing global.utoc and companion global.ucas");
            *mountTicks = 0;
            var start = Stopwatch.GetTimestamp();

            stage = "mounting containers";
            provider.SubmitKey(new FGuid(), aes);
            provider.Mount();
            provider.PostMount();
            var failed = provider.UnloadedVfs.Where(r => !r.Name.Equals("global.utoc", StringComparison.OrdinalIgnoreCase))
                .Select(r => r.Name).Order(StringComparer.Ordinal).ToArray();
            if (failed.Length != 0)
                throw new InvalidDataException($"Check AES key and container integrity. Unmounted: {string.Join(", ", failed)}");
            if (provider.GlobalData == null || provider.MountedVfs.Count == 0)
                throw new InvalidDataException("Expected global data and indexed game containers");
            // Discovery only needs physical paths. LoadVirtualPaths scans the entire
            // index for plugin aliases and belongs before the first virtual lookup.
            *mountTicks = Stopwatch.GetElapsedTime(start).Ticks;
            return GCHandle.ToIntPtr(GCHandle.Alloc(provider));
        }
        catch (Exception e)
        {
            try { provider?.Dispose(); } catch { /* Preserve the opening failure. */ }
            Error(error, size, $"{stage}: {e.Message}");
            return 0;
        }
    }

    // Container rows start a new group. A group may span several synchronous batches.
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int Discover(nint session, int rowSize, nint context,
        delegate* unmanaged[Cdecl]<nint, byte*, int, Row*, int, int> receive, byte* error, int size)
    {
        try
        {
            if (rowSize != sizeof(Row)) throw new InvalidDataException("Bridge row ABI mismatch");
            var provider = (DefaultFileProvider)GCHandle.FromIntPtr(session).Target!;
            var extensions = GameFile.UePackageExtensionsSet.GetAlternateLookup<ReadOnlySpan<char>>();
            var rows = new Row[4096];
            var bytes = new byte[512 * 1024];
            int used = 0, count = 0;

            void Flush()
            {
                fixed (byte* data = bytes)
                fixed (Row* records = rows)
                    if (receive(context, data, used, records, count) != 0)
                        throw new InvalidDataException("Native caller rejected package batch");
                used = count = 0;
            }

            void Add(string path, RowKind kind, ulong id = 0)
            {
                int capacity = Encoding.UTF8.GetMaxByteCount(path.Length);
                if (count == rows.Length || capacity > bytes.Length - used)
                {
                    if (count > 0) Flush();
                    if (capacity > bytes.Length) bytes = new byte[capacity];
                }
                int length = Encoding.UTF8.GetBytes(path, bytes.AsSpan(used));
                rows[count++] = new Row { Kind = kind, Length = length, PackageId = id };
                used += length;
            }

            foreach (var reader in provider.MountedVfs.OrderBy(r => r.Name, StringComparer.Ordinal))
            {
                Add(reader.Name, RowKind.Container);
                foreach (var file in reader.Files.Values)
                {
                    // Use the reader's package set without materializing Name and Extension.
                    var extension = Path.GetExtension(file.Path.AsSpan());
                    if (extension.IsEmpty || !extensions.Contains(extension[1..])) continue;
                    if (file is FIoStoreEntry io) Add(file.Path, RowKind.IoStore, io.ChunkId.ChunkId);
                    else Add(file.Path, RowKind.Pak);
                }
            }
            if (count > 0) Flush();
            return 0;
        }
        catch (Exception e)
        {
            Error(error, size, e.Message);
            return -1;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static void Close(nint session)
    {
        try
        {
            var handle = GCHandle.FromIntPtr(session);
            var provider = (DefaultFileProvider)handle.Target!;
            handle.Free();
            provider.Dispose();
        }
        catch { /* Destructors cannot propagate exceptions across the ABI. */ }
    }
}
