#nullable enable

namespace HyperEngine;

public sealed unsafe class SkeletalMesh : Mesh, INativeObject<SkeletalMesh>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle> sGetSkeleton =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle>)NativeBindings.Get("SkeletalMesh.GetSkeleton");

    internal SkeletalMesh(ObjectHandle handle) : base(handle) { }

    static string INativeObject<SkeletalMesh>.NativeClassName => "SkeletalMesh";
    static SkeletalMesh INativeObject<SkeletalMesh>.Create(ObjectHandle handle) => new(handle);

    public Skeleton? Skeleton
    {
        get
        {
            ObjectHandle skeleton = NativeError.Checked(sGetSkeleton(handle));
            return skeleton.IsNull ? null : new Skeleton(skeleton);
        }
    }
}
