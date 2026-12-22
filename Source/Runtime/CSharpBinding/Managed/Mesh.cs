#nullable enable

namespace HyperEngine;

public unsafe class Mesh : Object, INativeObject<Mesh>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int> sGetLODCount =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int>)NativeBindings.Get("Mesh.GetLODCount");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int> sGetMaterialCount =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int>)NativeBindings.Get("Mesh.GetMaterialCount");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, ObjectHandle> sGetMaterial =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, ObjectHandle>)NativeBindings.Get("Mesh.GetMaterial");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, int> sGetSectionCount =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, int>)NativeBindings.Get("Mesh.GetSectionCount");

    internal Mesh(ObjectHandle handle) : base(handle) { }

    static string INativeObject<Mesh>.NativeClassName => "Mesh";
    static Mesh INativeObject<Mesh>.Create(ObjectHandle handle) => new(handle);

    public int LODCount => NativeError.Checked(sGetLODCount(handle));

    public int MaterialCount => NativeError.Checked(sGetMaterialCount(handle));

    public Material? GetMaterial(int index)
    {
        ObjectHandle material = NativeError.Checked(sGetMaterial(handle, index));
        return material.IsNull ? null : new Material(material);
    }

    public int GetSectionCount(int lodLevel) => NativeError.Checked(sGetSectionCount(handle, lodLevel));
}
