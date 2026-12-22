#nullable enable

namespace HyperEngine;

public sealed unsafe class Skeleton : Object, INativeObject<Skeleton>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, int> sFindBoneIndex =
        (delegate* unmanaged[Cdecl]<ObjectHandle, nint, int>)NativeBindings.Get("Skeleton.FindBoneIndex");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, int> sFindSocketIndex =
        (delegate* unmanaged[Cdecl]<ObjectHandle, nint, int>)NativeBindings.Get("Skeleton.FindSocketIndex");

    internal Skeleton(ObjectHandle handle) : base(handle) { }

    static string INativeObject<Skeleton>.NativeClassName => "Skeleton";
    static Skeleton INativeObject<Skeleton>.Create(ObjectHandle handle) => new(handle);

    public int FindBoneIndex(HString name) => NativeError.Checked(sFindBoneIndex(handle, name.Handle));
    public int FindSocketIndex(HString name) => NativeError.Checked(sFindSocketIndex(handle, name.Handle));
}
