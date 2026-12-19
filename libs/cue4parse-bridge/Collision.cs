using CUE4Parse.UE4.Assets.Exports.StaticMesh;
using CUE4Parse.UE4.Objects.Core.Math;
using CUE4Parse.UE4.Objects.PhysicsEngine;
using CUE4Parse.UE4.Objects.UObject;

namespace Unweave;

public static unsafe partial class Bridge
{
    private static void Collision(UStaticMesh mesh, nint context,
        delegate* unmanaged[Cdecl]<nint, byte*, int, int> receive)
    {
        using var data = new MemoryStream();
        using var w = new BinaryWriter(data);
        void Vector(FVector v) { w.Write(v.X); w.Write(v.Y); w.Write(v.Z); }
        void Rotation(FRotator v) { w.Write(v.Pitch); w.Write(v.Yaw); w.Write(v.Roll); }
        void Shape(FKShapeElem shape, byte type)
        {
            w.Write(type); w.Write(shape.Name.Text ?? "");
            w.Write(shape.CollisionEnabled.ToString());
            w.Write(shape.RestOffset); w.Write(shape.bContributeToMass);
        }
        try
        {
            Link(w, mesh.GetOrDefault<FPackageIndex>("ComplexCollisionMesh"));
            var body = mesh.BodySetup?.ResolvedObject?.Object?.Value as UBodySetup;
            w.Write(body != null);
            if (body != null)
            {
                w.Write(body.BodySetupGuid.ToString());
                w.Write(body.CollisionTraceFlag.ToString());
                w.Write(body.PhysicsType.ToString());
                w.Write(body.CollisionReponse.ToString());
                w.Write(body.DefaultInstance.HasValue);
                if (body.DefaultInstance is { } state)
                {
                    w.Write(state.CollisionEnabled.ToString());
                    w.Write(state.ObjectType.ToString());
                    w.Write(state.CollisionProfileName?.Text ?? "");
                }
                var formats = body.CookedFormatData?.Formats;
                w.Write(formats?.Count ?? 0);
                foreach (var (name, bytes) in formats ?? [])
                {
                    w.Write(name.Text); w.Write(bytes.Header.ElementCount);
                    w.Write(bytes.Header.OffsetInFile); w.Write((uint)bytes.Header.BulkDataFlags);
                }
                var g = body.AggGeom;
                foreach (var s in g?.BoxElems ?? [])
                {
                    Shape(s, 1); Vector(s.Center); Rotation(s.Rotation);
                    w.Write(s.X); w.Write(s.Y); w.Write(s.Z);
                }
                foreach (var s in g?.SphereElems ?? [])
                {
                    Shape(s, 2); Vector(s.Center); w.Write(s.Radius);
                }
                foreach (var s in g?.SphylElems ?? [])
                {
                    Shape(s, 3); Vector(s.Center); Rotation(s.Rotation);
                    w.Write(s.Radius); w.Write(s.Length);
                }
                foreach (var s in g?.TaperedCapsuleElems ?? [])
                {
                    Shape(s, 4); Vector(s.Center); Rotation(s.Rotation);
                    w.Write(s.Radius0); w.Write(s.Radius1); w.Write(s.Length);
                }
                foreach (var s in g?.ConvexElems ?? [])
                {
                    Shape(s, 5);
                    Vector(s.Transform.Translation);
                    var q = s.Transform.Rotation;
                    w.Write(q.X); w.Write(q.Y); w.Write(q.Z); w.Write(q.W);
                    Vector(s.Transform.Scale3D);
                    w.Write(s.VertexData.Length);
                    foreach (var v in s.VertexData) Vector(v);
                    w.Write(s.IndexData.Length);
                    foreach (var i in s.IndexData) w.Write(i);
                }
                w.Write((byte)0);
            }
        }
        catch (Exception e)
        {
            data.SetLength(0);
            w.Write(e.GetBaseException().Message);
            fixed (byte* bytes = data.GetBuffer())
                if (receive(context, bytes, -checked((int)data.Length)) != 0)
                    throw new InvalidDataException("Rejected collision issue");
            return;
        }
        fixed (byte* bytes = data.GetBuffer())
            if (receive(context, bytes, checked((int)data.Length)) != 0)
                throw new InvalidDataException("Rejected collision metadata");
    }
}
