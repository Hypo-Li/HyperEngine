#nullable enable

namespace HyperEngine;

public unsafe class MeshRenderer : Component, INativeObject<MeshRenderer>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int> sGetOverrideMaterialCount =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int>)NativeBindings.Get("MeshRenderer.GetOverrideMaterialCount");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, ObjectHandle> sGetOverrideMaterial =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, ObjectHandle>)NativeBindings.Get("MeshRenderer.GetOverrideMaterial");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, ObjectHandle, byte> sSetOverrideMaterial =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, ObjectHandle, byte>)NativeBindings.Get("MeshRenderer.SetOverrideMaterial");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, ObjectHandle> sGetEffectiveMaterial =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, ObjectHandle>)NativeBindings.Get("MeshRenderer.GetEffectiveMaterial");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, sbyte> sGetSortOrder =
        (delegate* unmanaged[Cdecl]<ObjectHandle, sbyte>)NativeBindings.Get("MeshRenderer.GetSortOrder");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, sbyte, void> sSetSortOrder =
        (delegate* unmanaged[Cdecl]<ObjectHandle, sbyte, void>)NativeBindings.Get("MeshRenderer.SetSortOrder");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte> sIsCastShadow =
        (delegate* unmanaged[Cdecl]<ObjectHandle, byte>)NativeBindings.Get("MeshRenderer.IsCastShadow");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte, void> sSetCastShadow =
        (delegate* unmanaged[Cdecl]<ObjectHandle, byte, void>)NativeBindings.Get("MeshRenderer.SetCastShadow");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte> sIsReceiveDecals =
        (delegate* unmanaged[Cdecl]<ObjectHandle, byte>)NativeBindings.Get("MeshRenderer.IsReceiveDecals");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte, void> sSetReceiveDecals =
        (delegate* unmanaged[Cdecl]<ObjectHandle, byte, void>)NativeBindings.Get("MeshRenderer.SetReceiveDecals");

    internal MeshRenderer(ObjectHandle handle) : base(handle) { }

    static string INativeObject<MeshRenderer>.NativeClassName => "MeshRenderer";
    static MeshRenderer INativeObject<MeshRenderer>.Create(ObjectHandle handle) => new(handle);

    public int OverrideMaterialCount => NativeError.Checked(sGetOverrideMaterialCount(handle));

    public sbyte SortOrder
    {
        get => NativeError.Checked(sGetSortOrder(handle));
        set
        {
            sSetSortOrder(handle, value);
            NativeError.Check();
        }
    }

    public bool CastShadow
    {
        get => NativeError.Checked(sIsCastShadow(handle)) != 0;
        set
        {
            sSetCastShadow(handle, value ? (byte)1 : (byte)0);
            NativeError.Check();
        }
    }

    public bool ReceiveDecals
    {
        get => NativeError.Checked(sIsReceiveDecals(handle)) != 0;
        set
        {
            sSetReceiveDecals(handle, value ? (byte)1 : (byte)0);
            NativeError.Check();
        }
    }

    public Material? GetOverrideMaterial(int index)
    {
        ObjectHandle material = NativeError.Checked(sGetOverrideMaterial(handle, index));
        return material.IsNull ? null : new Material(material);
    }

    public bool SetOverrideMaterial(int index, Material? material) =>
        NativeError.Checked(sSetOverrideMaterial(handle, index, material is null ? default : material.handle)) != 0;

    public Material? GetEffectiveMaterial(int index)
    {
        ObjectHandle material = NativeError.Checked(sGetEffectiveMaterial(handle, index));
        return material.IsNull ? null : new Material(material);
    }
}
