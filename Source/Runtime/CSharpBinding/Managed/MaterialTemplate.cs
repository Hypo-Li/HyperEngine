#nullable enable

using System.Runtime.InteropServices;

namespace HyperEngine;

public sealed unsafe class MaterialTemplate : Material, INativeObject<MaterialTemplate>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int> sGetParameterCount =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int>)NativeBindings.Get("MaterialTemplate.GetParameterCount");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, byte*> sGetParameterName =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, byte*>)NativeBindings.Get("MaterialTemplate.GetParameterName");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, int> sGetParameterIndex =
        (delegate* unmanaged[Cdecl]<ObjectHandle, nint, int>)NativeBindings.Get("MaterialTemplate.GetParameterIndex");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte> sGetBlendMode =
        (delegate* unmanaged[Cdecl]<ObjectHandle, byte>)NativeBindings.Get("MaterialTemplate.GetBlendMode");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte> sGetShadingModel =
        (delegate* unmanaged[Cdecl]<ObjectHandle, byte>)NativeBindings.Get("MaterialTemplate.GetShadingModel");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte> sIsDoubleSided =
        (delegate* unmanaged[Cdecl]<ObjectHandle, byte>)NativeBindings.Get("MaterialTemplate.IsDoubleSided");

    internal MaterialTemplate(ObjectHandle handle) : base(handle) { }

    static string INativeObject<MaterialTemplate>.NativeClassName => "MaterialTemplate";
    static MaterialTemplate INativeObject<MaterialTemplate>.Create(ObjectHandle handle) => new(handle);

    public int ParameterCount => NativeError.Checked(sGetParameterCount(handle));

    public BlendMode BlendMode => (BlendMode)NativeError.Checked(sGetBlendMode(handle));

    public ShadingModel ShadingModel => (ShadingModel)NativeError.Checked(sGetShadingModel(handle));

    public bool IsDoubleSided => NativeError.Checked(sIsDoubleSided(handle)) != 0;

    public string GetParameterName(int index)
    {
        byte* name = sGetParameterName(handle, index);
        NativeError.Check();
        return Marshal.PtrToStringUTF8((nint)name) ?? "";
    }

    public int GetParameterIndex(HString name) =>
        NativeError.Checked(sGetParameterIndex(handle, name.Handle));
}
