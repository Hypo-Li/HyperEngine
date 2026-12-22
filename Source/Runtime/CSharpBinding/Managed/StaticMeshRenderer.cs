#nullable enable

using System;

namespace HyperEngine;

public sealed unsafe class StaticMeshRenderer : MeshRenderer, INativeObject<StaticMeshRenderer>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle> sGetMesh =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle>)NativeBindings.Get("StaticMeshRenderer.GetMesh");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, byte> sSetMesh =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, byte>)NativeBindings.Get("StaticMeshRenderer.SetMesh");

    internal StaticMeshRenderer(ObjectHandle handle) : base(handle) { }

    static string INativeObject<StaticMeshRenderer>.NativeClassName => "StaticMeshRenderer";
    static StaticMeshRenderer INativeObject<StaticMeshRenderer>.Create(ObjectHandle handle) => new(handle);

    public StaticMesh? Mesh
    {
        get
        {
            ObjectHandle mesh = NativeError.Checked(sGetMesh(handle));
            return mesh.IsNull ? null : new StaticMesh(mesh);
        }
        set
        {
            if (NativeError.Checked(sSetMesh(handle, value is null ? default : value.handle)) == 0)
                throw new InvalidOperationException("The mesh is not valid.");
        }
    }
}
