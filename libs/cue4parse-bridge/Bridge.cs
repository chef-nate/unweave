using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using CUE4Parse.Compression;
using CUE4Parse.Encryption.Aes;
using CUE4Parse.FileProvider;
using CUE4Parse.MappingsProvider.Usmap;
using CUE4Parse.UE4.Assets.Exports.Texture;
using CUE4Parse.UE4.IO.Objects;
using CUE4Parse.UE4.Objects.Core.Misc;
using CUE4Parse.UE4.Versions;

namespace Unweave;

public static unsafe class Bridge
{
    [StructLayout(LayoutKind.Sequential)]
    public struct PathView
    {
        public byte* Data;
        public int Length;
        public override string ToString() => Length == 0 ? "" : Encoding.UTF8.GetString(Data, Length);
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct Row
    {
        public ulong PackageId;
        public int Length;
        public int IsIoStore;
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
            provider = new DefaultFileProvider(directory, SearchOption.TopDirectoryOnly,
                new VersionContainer(EGame.GAME_Valorant, ETexturePlatform.DesktopMobile),
                StringComparer.OrdinalIgnoreCase);
            provider.MappingsContainer = mappings;
            provider.ReadShaderMaps = true;
            provider.Initialize();
            var registered = provider.UnloadedVfs.Select(r => r.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
            foreach (string file in Directory.EnumerateFiles(directory))
            {
                if (Path.GetExtension(file).ToLowerInvariant() is ".pak" or ".utoc" &&
                    !registered.Contains(Path.GetFileName(file)))
                    throw new InvalidDataException($"Could not register {file}. Check container and companion files.");
            }
            if (!registered.Contains("global.utoc"))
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
            provider.LoadVirtualPaths();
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

    // One synchronous batch per mounted container. The receiver copies all views before returning.
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int Discover(nint session, int rowSize, nint context,
        delegate* unmanaged[Cdecl]<nint, byte*, int, Row*, int, int> receive, byte* error, int size)
    {
        try
        {
            if (rowSize != sizeof(Row)) throw new InvalidDataException("Bridge row ABI mismatch");
            var provider = (DefaultFileProvider)GCHandle.FromIntPtr(session).Target!;
            foreach (var reader in provider.MountedVfs.OrderBy(r => r.Name, StringComparer.Ordinal))
            {
                var files = reader.Files.Values.Where(f => f.IsUePackage).ToArray();
                // The first row names the container. Subsequent paths follow in the same byte span.
                var rows = new Row[files.Length + 1];
                int total = rows[0].Length = Encoding.UTF8.GetByteCount(reader.Name);
                for (int i = 0; i < files.Length; i++)
                {
                    ref var row = ref rows[i + 1];
                    row.Length = Encoding.UTF8.GetByteCount(files[i].Path);
                    total = checked(total + row.Length);
                    if (files[i] is FIoStoreEntry io)
                    {
                        row.IsIoStore = 1;
                        row.PackageId = io.ChunkId.ChunkId;
                    }
                }
                var bytes = GC.AllocateUninitializedArray<byte>(total);
                int offset = Encoding.UTF8.GetBytes(reader.Name, bytes);
                foreach (var file in files)
                    offset += Encoding.UTF8.GetBytes(file.Path, bytes.AsSpan(offset));
                fixed (byte* data = bytes)
                fixed (Row* records = rows)
                    if (receive(context, data, offset, records, rows.Length) != 0)
                        throw new InvalidDataException("Native caller rejected package batch");
            }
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
