#nullable enable

using System;

namespace HyperEngine;

public sealed unsafe class SkeletalMeshRenderer : MeshRenderer, INativeObject<SkeletalMeshRenderer>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle> sGetMesh =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle>)NativeBindings.Get("SkeletalMeshRenderer.GetMesh");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, double3*, byte> sGetSocketWorldPosition =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, double3*, byte>)NativeBindings.Get("SkeletalMeshRenderer.GetSocketWorldPosition");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, Quaternion, byte> sSetBoneLocalRotationOffset =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, Quaternion, byte>)NativeBindings.Get("SkeletalMeshRenderer.SetBoneLocalRotationOffset");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, byte> sClearBoneLocalRotationOffset =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, byte>)NativeBindings.Get("SkeletalMeshRenderer.ClearBoneLocalRotationOffset");

    internal SkeletalMeshRenderer(ObjectHandle handle) : base(handle) { }

    static string INativeObject<SkeletalMeshRenderer>.NativeClassName => "SkeletalMeshRenderer";
    static SkeletalMeshRenderer INativeObject<SkeletalMeshRenderer>.Create(ObjectHandle handle) => new(handle);

    public SkeletalMesh? Mesh
    {
        get
        {
            ObjectHandle mesh = NativeError.Checked(sGetMesh(handle));
            return mesh.IsNull ? null : new SkeletalMesh(mesh);
        }
    }

    public bool GetSocketWorldPosition(int socketIndex, out double3 position)
    {
        double3 result = default;
        bool found = NativeError.Checked(sGetSocketWorldPosition(handle, socketIndex, &result)) != 0;
        position = result;
        return found;
    }


    public void SetBoneLocalRotationOffset(int boneIndex, Quaternion offset)
    {
        if (NativeError.Checked(sSetBoneLocalRotationOffset(handle, boneIndex, offset)) == 0)
            throw new ArgumentException("The bone index or rotation offset is invalid.");
    }

    public void ClearBoneLocalRotationOffset(int boneIndex)
    {
        if (NativeError.Checked(sClearBoneLocalRotationOffset(handle, boneIndex)) == 0)
            throw new ArgumentOutOfRangeException(nameof(boneIndex));
    }
}
