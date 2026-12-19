using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using CUE4Parse.Compression;
using CUE4Parse.UE4.IO;
using CUE4Parse.UE4.IO.Objects;
using CUE4Parse.UE4.Readers;
using CUE4Parse.UE4.Shaders;

namespace Unweave;

public static unsafe partial class Bridge
{
    private const int MaxShaderBytes = 64 << 20;

    // Emit each file separately. Native code copies only the tables it retains.
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int ShaderCatalog(nint session, nint context,
        delegate* unmanaged[Cdecl]<nint, int, PathView*, PathView*, byte*, int, int> receive,
        byte* error, int size)
    {
        string path = "";
        try
        {
            var provider = (CookProvider)GCHandle.FromIntPtr(session).Target!;
            foreach (var reader in provider.MountedVfs.OrderBy(r => r.Name, StringComparer.Ordinal))
            {
                var container = Encoding.UTF8.GetBytes(reader.Name);
                bool Send(int kind, byte[] data)
                {
                    var name = Encoding.UTF8.GetBytes(path);
                    fixed (byte* p = name, c = container, bytes = data)
                    {
                        var file = new PathView { Data = p, Length = name.Length };
                        var owner = new PathView { Data = c, Length = container.Length };
                        int status = receive(context, kind, &owner, &file, bytes, data.Length);
                        if (status < 0) throw new BatchRejected();
                        return status == 0;
                    }
                }
                if (reader is IoStoreReader io)
                {
                    path = reader.Name;
                    var headers = io.TocResource.ChunkIds.Where(c => c.ChunkType == (byte)EIoChunkType5.ContainerHeader).Take(2).ToArray();
                    if (headers.Length > 0)
                    {
                        if (headers.Length != 1 || !io.TryResolve(headers[0], out var range) || range.Length > MaxShaderBytes)
                            throw new InvalidDataException("Invalid package store header");
                        if (!Send(0, io.Read(headers[0]))) return 0;
                    }
                }
                foreach (var file in reader.Files.Values)
                {
                    bool pipeline = file.Path.EndsWith(".upipelinecache", StringComparison.OrdinalIgnoreCase);
                    if (!pipeline && !file.Path.EndsWith(".ushaderbytecode", StringComparison.OrdinalIgnoreCase)) continue;
                    path = file.Path;
                    try
                    {
                        if (file.Size > MaxShaderBytes) throw new InvalidDataException("Oversized shader metadata");
                        using var ar = file.CreateReader();
                        if (!pipeline)
                        {
                            if (file is not FIoStoreEntry || ar.Read<uint>() != 1)
                                throw new InvalidDataException("Unsupported shader archive profile");
                            ar.Position = 0;
                            if (!Send(1, ar.ReadBytes(checked((int)ar.Length)))) return 0;
                            continue;
                        }
                        var cache = new FPipelineCacheFile(ar);
                        if ((int)cache.Header.Version != 25) throw new InvalidDataException("Unsupported pipeline cache version");
                        using var buffer = new MemoryStream();
                        using var w = new BinaryWriter(buffer);
                        w.Write(cache.Header.GameVersion); w.Write((int)cache.Header.Platform);
                        w.Write(cache.Header.TableOffset); w.Write(cache.PSOs.Count);
                        ulong previous = 49;
                        foreach (var (key, meta) in cache.TOC.MetaData.OrderBy(x => x.Value.FileOffset))
                        {
                            if (meta.FileOffset < previous || meta.FileOffset > cache.Header.TableOffset ||
                                meta.FileSize > cache.Header.TableOffset - meta.FileOffset)
                                throw new InvalidDataException($"Bad PSO span {key}");
                            previous = meta.FileOffset + meta.FileSize;
                            var pso = cache.PSOs[key];
                            w.Write(key); w.Write((uint)meta.FileOffset); w.Write((uint)meta.FileSize);
                            w.Write(pso.GraphicsDesc is { } g ? (int)g.RasterizerState.CullMode : -1);
                            w.Write(meta.Shaders?.Length ?? 0);
                            foreach (var hash in meta.Shaders ?? []) w.Write(hash.ToString());
                        }
                        ar.Position = 0;
                        w.Write(checked((int)ar.Length)); w.Write(ar.ReadBytes((int)ar.Length));
                        if (!Send(2, buffer.ToArray())) return 0;
                    }
                    catch (Exception e) when (e is not BatchRejected)
                    {
                        if (!Send(3, Encoding.UTF8.GetBytes(e.GetBaseException().Message))) return 0;
                    }
                }
            }
            return 0;
        }
        catch (Exception e)
        {
            Error(error, size, $"Shader metadata '{path}': {e.GetBaseException().Message}");
            return -1;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int ShaderGroup(nint session, PathView* owner, byte* id, int packed, int unpacked,
        nint context, delegate* unmanaged[Cdecl]<nint, PathView*, byte*, int, int> receive,
        byte* error, int size)
    {
        try
        {
            if (sizeof(FIoChunkId) != 12 || packed <= 0 || unpacked < packed || unpacked > MaxShaderBytes)
                throw new InvalidDataException("Invalid group lengths");
            var provider = (CookProvider)GCHandle.FromIntPtr(session).Target!;
            var chunk = Unsafe.ReadUnaligned<FIoChunkId>(id);
            if (chunk.ChunkType != (byte)EIoChunkType5.ShaderCode)
                throw new InvalidDataException("Expected shader code chunk");
            var name = owner->ToString();
            // TryResolve may accept a hash match, and FIoChunkId.Equals ignores the index.
            // Check the exact serialized ID at the range that Read will use.
            bool Matches(IoStoreReader reader)
            {
                if (!reader.TryResolve(chunk, out var range) || range.Length != (ulong)packed)
                    return false;
                var toc = reader.TocResource;
                for (int i = 0; i < toc.ChunkIds.Length; ++i)
                {
                    if (toc.ChunkIds[i].ChunkId != chunk.ChunkId) continue;
                    var entry = toc.ChunkOffsetLengths[i];
                    if (entry.Offset == range.Offset && entry.Length == range.Length &&
                        MemoryMarshal.AsBytes(toc.ChunkIds.AsSpan(i, 1)).SequenceEqual(new ReadOnlySpan<byte>(id, 12)))
                        return true;
                }
                return false;
            }
            var reader = provider.MountedVfs.OfType<IoStoreReader>()
                .OrderByDescending(r => r.Name == name).ThenBy(r => r.Name, StringComparer.Ordinal)
                .FirstOrDefault(Matches);
            if (reader == null)
                throw new InvalidDataException("Missing shader group or wrong packed size");
            var raw = reader.Read(chunk);
            if (raw.Length != packed) throw new InvalidDataException("Short packed group");
            if (packed != unpacked)
            {
                using var ar = new FByteArchive(reader.Name, raw);
                raw = Compression.Decompress(raw, unpacked, CompressionMethod.Oodle, ar);
            }
            if (raw.Length != unpacked) throw new InvalidDataException("Short decoded group");
            var origin = Encoding.UTF8.GetBytes(reader.Name);
            fixed (byte* bytes = raw, c = origin)
            {
                var view = new PathView { Data = c, Length = origin.Length };
                if (receive(context, &view, bytes, raw.Length) != 0)
                    throw new InvalidDataException("Rejected shader group");
            }
            return 0;
        }
        catch (Exception e)
        {
            Error(error, size, $"Shader group: {e.GetBaseException().Message}");
            return -1;
        }
    }
}
