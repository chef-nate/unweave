using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using AssetRipper.TextureDecoder.Bc;
using AssetRipper.TextureDecoder.Rgb.Formats;
using CUE4Parse.UE4.Assets.Exports.Texture;

namespace Unweave;

public static unsafe partial class Bridge
{
    [StructLayout(LayoutKind.Sequential)]
    public struct TextureInfo
    {
        public PathView Path, Type, Container, Format, Compression, Filter, Group, X, Y, Z;
        public int Index, Width, Height, Slices, First, Srgb, Cube, Virtual, Count, Length;
        public byte* Bytes;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct MipInfo
    {
        public long Offset;
        public int Width, Height, Depth, Elements;
        public uint Size, Flags;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int ReadTexture(nint session, PathView* input, int ordinal, int infoSize, int mipSize,
        nint context, delegate* unmanaged[Cdecl]<nint, TextureInfo*, MipInfo*, int> receive,
        byte* error, int size)
    {
        string path = "";
        try
        {
            if (infoSize != sizeof(TextureInfo) || mipSize != sizeof(MipInfo))
                throw new InvalidDataException("Bridge texture ABI mismatch");
            path = input->ToString();
            int dot = path.IndexOf('.', path.LastIndexOf('/') + 1);
            if (!path.StartsWith('/') || dot < 1) throw new ArgumentException("Expected /Root/Package.Texture");
            var provider = (CookProvider)GCHandle.FromIntPtr(session).Target!;
            provider.EnsureVirtualPaths();
            var package = provider.LoadPackage(path[..dot]);
            var selected = SelectExport(package, path[(dot + 1)..]);
            if (selected.Object?.Value is not UTexture texture)
                throw new InvalidDataException("Expected a texture export");
            var data = texture.PlatformData;
            var mips = data.Mips ?? [];
            var rows = new MipInfo[mips.Length];
            for (int i = 0; i < mips.Length; ++i)
            {
                var m = mips[i];
                var header = m.BulkData?.Header;
                rows[i] = new MipInfo {
                    Width = m.SizeX, Height = m.SizeY, Depth = m.SizeZ,
                    Offset = header?.OffsetInFile ?? -1, Size = header?.SizeOnDisk ?? 0,
                    Elements = header?.ElementCount ?? -1, Flags = (uint)(header?.BulkDataFlags ?? 0)
                };
            }
            byte[] payload = [];
            if (ordinal != -1)
            {
                if ((uint)ordinal >= mips.Length)
                    throw new InvalidDataException($"Mip {ordinal} outside serialized count {mips.Length}");
                payload = mips[ordinal].BulkData?.Data ?? [];
                if (payload.Length == 0 || payload.Length != rows[ordinal].Elements)
                    throw new InvalidDataException($"Mip {ordinal} missing or incomplete ({payload.Length}/{rows[ordinal].Elements})");
            }
            string[] fields = [selected.GetPathName(), texture.ExportType, package.ArchiveName ?? "",
                data.PixelFormat ?? texture.Format.ToString(), texture.CompressionSettings.ToString(),
                texture.Filter.ToString(), texture.LODGroup.ToString(), texture.GetTextureAddressX().ToString(),
                texture.GetTextureAddressY().ToString(), texture.GetTextureAddressZ().ToString()];
            var buffer = new byte[Encoding.UTF8.GetMaxByteCount(fields.Sum(f => f.Length))];
            fixed (byte* bytes = payload, strings = buffer)
            fixed (MipInfo* mip = rows)
            {
                var text = new TextBuffer(strings, buffer.Length);
                var info = new TextureInfo {
                    Path = text.Put(fields[0]), Type = text.Put(fields[1]), Container = text.Put(fields[2]),
                    Format = text.Put(fields[3]), Compression = text.Put(fields[4]), Filter = text.Put(fields[5]),
                    Group = text.Put(fields[6]), X = text.Put(fields[7]), Y = text.Put(fields[8]), Z = text.Put(fields[9]),
                    Index = selected.ExportIndex, Width = data.SizeX, Height = data.SizeY,
                    Slices = data.GetNumSlices(), First = data.FirstMipToSerialize, Srgb = texture.SRGB ? 1 : 0,
                    Cube = data.IsCubemap() ? 1 : 0, Virtual = data.VTData != null ? 1 : 0,
                    Count = rows.Length, Length = payload.Length, Bytes = bytes
                };
                if (receive(context, &info, mip) != 0) throw new InvalidDataException("Rejected texture");
            }
            return 0;
        }
        catch (Exception e)
        {
            Error(error, size, $"Reading texture '{path}': {e.GetBaseException().Message}");
            return -1;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int DecodeBlocks(int bc, int width, int height, byte* input, int length,
        byte* output, int capacity, byte* error, int size)
    {
        try
        {
            var src = new ReadOnlySpan<byte>(input, length);
            var dst = new Span<byte>(output, capacity);
            int consumed = bc switch {
                1 => Bc1.Decompress<ColorRGBA<byte>, byte>(src, width, height, dst),
                2 => Bc2.Decompress<ColorRGBA<byte>, byte>(src, width, height, dst),
                3 => Bc3.Decompress<ColorRGBA<byte>, byte>(src, width, height, dst),
                4 => Bc4.Decompress<ColorR<byte>, byte>(src, width, height, dst),
                5 => Bc5.Decompress<ColorRG<byte>, byte>(src, width, height, dst),
                6 => Bc6h.Decompress<ColorRGB<Half>, Half>(src, width, height, false, dst),
                7 => Bc7.Decompress<ColorRGBA<byte>, byte>(src, width, height, dst),
                _ => throw new InvalidDataException("Unsupported block format")
            };
            if (consumed != length) throw new InvalidDataException("Unexpected compressed length");
            return 0;
        }
        catch (Exception e)
        {
            Error(error, size, e.GetBaseException().Message);
            return -1;
        }
    }
}
