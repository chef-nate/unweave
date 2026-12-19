using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using CUE4Parse.UE4.Assets;
using CUE4Parse.UE4.Assets.Exports.StaticMesh;
using CUE4Parse.UE4.Objects.Core.Math;
using CUE4Parse.UE4.Objects.Meshes;

namespace Unweave;

public static unsafe partial class Bridge
{
    [StructLayout(LayoutKind.Sequential)]
    public struct MeshInfo
    {
        public PathView Path, Type, Container, Slot;
        public int Index, Link, HasBounds, Shared, Collision, Lightmap, HasLightmap;
        public uint Nanite;
        public FVector Origin, Extent;
        public float Radius;
        public int Body, HasUV, Initialized, OverrideDensities;
        public fixed float Densities[4];
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct LodData
    {
        public int Sections, Positions, Basis, Channels, Colors;
        public fixed int Indices[6];
        public fixed int Widths[6];
        public int Missing;
        public int Full, High, HasScreen;
        public float Screen, Deviation;
        public int* SectionData;
        public FVector* PositionData;
        public uint* BasisData;
        public FMeshUVFloat* UVData;
        public FColor* ColorData;
        public uint* Main, Reversed, Depth, ReversedDepth, Wireframe, Adjacency;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int ReadMesh(nint session, PathView* input, int headerSize, int lodSize,
        nint context, delegate* unmanaged[Cdecl]<nint, MeshInfo*, int> receive,
        delegate* unmanaged[Cdecl]<nint, LodData*, int> reserve,
        delegate* unmanaged[Cdecl]<nint, byte*, int, int> collision, ulong* allocated, byte* error, int size)
    {
        long start = GC.GetAllocatedBytesForCurrentThread();
        string path = "";
        try
        {
            if (headerSize != sizeof(MeshInfo) || lodSize != sizeof(LodData) ||
                sizeof(FVector) != 12 || sizeof(FColor) != 4 || sizeof(FMeshUVFloat) != 8)
                throw new InvalidDataException("Bridge mesh ABI mismatch");
            path = input->ToString();
            int dot = path.IndexOf('.', path.LastIndexOf('/') + 1);
            if (!path.StartsWith('/') || dot < 1) throw new ArgumentException("Expected /Root/Package.Mesh");
            var provider = (CookProvider)GCHandle.FromIntPtr(session).Target!;
            provider.EnsureVirtualPaths();
            var package = provider.LoadPackage(path[..dot]);
            var selected = SelectExport(package, path[(dot + 1)..]);
            if (selected.Object?.Value is not UStaticMesh mesh)
                throw new InvalidDataException("Expected a StaticMesh export");
            var data = mesh.RenderData;
            var info = new MeshInfo {
                Shared = data?.bLODsShareStaticLighting == true ? 1 : 0,
                Collision = mesh.LODForCollision,
                Nanite = data?.NaniteResources?.NumInputTriangles ?? 0
            };
            if (mesh.TryGetValue(out int channel, "LightMapCoordinateIndex"))
            {
                info.Lightmap = channel;
                info.HasLightmap = 1;
            }
            if (data?.Bounds is { } bounds)
            {
                info.HasBounds = 1;
                info.Origin = bounds.Origin;
                info.Extent = bounds.BoxExtent;
                info.Radius = bounds.SphereRadius;
            }
            SendMesh(context, receive, info, selected, "");
            if (mesh.BodySetup is { IsNull: false } body)
                SendMesh(context, receive, new MeshInfo { Link = body.Index, Body = 1 },
                    body.ResolvedObject, "");
            Collision(mesh, context, collision);
            foreach (var slot in mesh.StaticMaterials)
            {
                var link = slot.MaterialInterface;
                var material = new MeshInfo { Link = link?.Index ?? 0 };
                if (slot.UVChannelData is { } uv)
                {
                    if (uv.LocalUVDensities is not { Length: 4 })
                        throw new InvalidDataException("Unexpected material UV density count");
                    material.HasUV = 1;
                    material.Initialized = uv.bInitialized ? 1 : 0;
                    material.OverrideDensities = uv.bOverrideDensities ? 1 : 0;
                    for (int i = 0; i < 4; ++i) material.Densities[i] = uv.LocalUVDensities[i];
                }
                SendMesh(context, receive, material,
                    link is { IsNull: false } ? link.ResolvedObject : null, slot.MaterialSlotName?.Text ?? "");
            }
            if (data?.LODs is { } lods)
                for (int i = 0; i < lods.Length; ++i)
                    Fill(context, reserve, lods[i], i < data.ScreenSize.Length ? data.ScreenSize[i] : null);
            return 0;
        }
        catch (Exception e)
        {
            Error(error, size, $"Reading mesh '{path}': {e.GetBaseException().Message}");
            return -1;
        }
        finally { *allocated = (ulong)(GC.GetAllocatedBytesForCurrentThread() - start); }
    }

    private static void SendMesh(nint context, delegate* unmanaged[Cdecl]<nint, MeshInfo*, int> receive,
        MeshInfo info, ResolvedObject? target, string slot)
    {
        string path = target?.GetPathName() ?? "";
        string type = target?.Class?.Name.Text ?? "";
        string container = target?.Package.ArchiveName ?? "";
        info.Index = target?.ExportIndex ?? -1;
        int chars = checked(path.Length + type.Length + container.Length + slot.Length);
        int capacity = Encoding.UTF8.GetMaxByteCount(chars);
        Span<byte> buffer = capacity <= 1024 ? stackalloc byte[capacity] : new byte[capacity];
        fixed (byte* bytes = buffer)
        {
            var text = new TextBuffer(bytes, buffer.Length);
            info.Path = text.Put(path);
            info.Type = text.Put(type);
            info.Container = text.Put(container);
            info.Slot = text.Put(slot);
            if (receive(context, &info) != 0) throw new InvalidDataException("Rejected mesh metadata");
        }
    }

    private static void Fill(nint context, delegate* unmanaged[Cdecl]<nint, LodData*, int> reserve,
        FStaticMeshLODResources lod, float? screen)
    {
        var vertices = lod.VertexBuffer;
        var positions = lod.PositionVertexBuffer?.Verts;
        var colors = lod.ColorVertexBuffer?.Data;
        var row = new LodData {
            Sections = lod.Sections.Length, Positions = positions?.Length ?? 0,
            Basis = vertices?.UV.Length ?? 0, Channels = vertices?.NumTexCoords ?? 0,
            Colors = colors?.Length ?? 0, Full = vertices?.UseFullPrecisionUVs == true ? 1 : 0,
            High = vertices?.UseHighPrecisionTangentBasis == true ? 1 : 0,
            HasScreen = screen.HasValue ? 1 : 0, Screen = screen ?? 0, Deviation = lod.MaxDeviation
        };
        row.Missing = (int)lod.Buffers;
        static void Describe(ref LodData row, int i, FRawStaticIndexBuffer? buffer)
        {
            row.Indices[i] = buffer?.Buffer?.Length ?? 0;
            row.Widths[i] = buffer?.SourceBits ?? 0;
        }
        Describe(ref row, 0, lod.IndexBuffer);
        Describe(ref row, 1, lod.ReversedIndexBuffer);
        Describe(ref row, 2, lod.DepthOnlyIndexBuffer);
        Describe(ref row, 3, lod.ReversedDepthOnlyIndexBuffer);
        Describe(ref row, 4, lod.WireframeIndexBuffer);
        Describe(ref row, 5, lod.AdjacencyIndexBuffer);
        if (reserve(context, &row) != 0) throw new InvalidDataException("Rejected LOD dimensions");

        positions.AsSpan().CopyTo(new Span<FVector>(row.PositionData, row.Positions));
        colors.AsSpan().CopyTo(new Span<FColor>(row.ColorData, row.Colors));
        for (int i = 0; i < row.Basis; ++i)
        {
            var v = vertices!.UV[i];
            if (v.UV.Length != row.Channels) throw new InvalidDataException($"UV count at vertex {i}");
            v.UV.CopyTo(new Span<FMeshUVFloat>(row.UVData + checked(i * row.Channels), row.Channels));
            // Undo the pinned reader's unsigned bias for UE signed packed normals.
            row.BasisData[2*i] = v.Normal[0].Data ^ 0x80808080u;
            row.BasisData[2*i+1] = v.Normal[2].Data ^ 0x80808080u;
        }
        for (int i = 0; i < row.Sections; ++i)
        {
            var s = lod.Sections[i];
            int* dst = row.SectionData + 10*i;
            dst[0] = s.MaterialIndex; dst[1] = s.FirstIndex; dst[2] = s.NumTriangles;
            dst[3] = s.MinVertexIndex; dst[4] = s.MaxVertexIndex;
            dst[5] = s.bEnableCollision ? 1 : 0; dst[6] = s.bCastShadow ? 1 : 0;
            dst[7] = s.bForceOpaque ? 1 : 0; dst[8] = s.bVisibleInRayTracing ? 1 : 0;
            dst[9] = s.bAffectDistanceFieldLighting ? 1 : 0;
        }
        static void Copy(FRawIndexBuffer? b, uint* dst)
        {
            if (b?.Buffer is { } values) values.CopyTo(new Span<uint>(dst, values.Length));
        }
        Copy(lod.IndexBuffer, row.Main);
        Copy(lod.ReversedIndexBuffer, row.Reversed);
        Copy(lod.DepthOnlyIndexBuffer, row.Depth);
        Copy(lod.ReversedDepthOnlyIndexBuffer, row.ReversedDepth);
        Copy(lod.WireframeIndexBuffer, row.Wireframe);
        Copy(lod.AdjacencyIndexBuffer, row.Adjacency);
    }
}
