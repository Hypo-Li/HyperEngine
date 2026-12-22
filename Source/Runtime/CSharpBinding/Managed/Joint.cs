#nullable enable

namespace HyperEngine;

public unsafe class Joint : Component, INativeObject<Joint>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle> sGetCollider = (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle>)NativeBindings.Get("Joint.GetCollider");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, void> sSetCollider = (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, void>)NativeBindings.Get("Joint.SetCollider");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle> sGetConnectedCollider = (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle>)NativeBindings.Get("Joint.GetConnectedCollider");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, void> sSetConnectedCollider = (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, void>)NativeBindings.Get("Joint.SetConnectedCollider");
    internal Joint(ObjectHandle handle) : base(handle) { }
    static string INativeObject<Joint>.NativeClassName => "Joint";
    static Joint INativeObject<Joint>.Create(ObjectHandle handle) => new(handle);
    public Collider? Collider
    {
        get { ObjectHandle value = NativeError.Checked(sGetCollider(handle)); return value.IsNull ? null : new Collider(value); }
        set { sSetCollider(handle, value?.handle ?? default); NativeError.Check(); }
    }
    public Collider? ConnectedCollider
    {
        get { ObjectHandle value = NativeError.Checked(sGetConnectedCollider(handle)); return value.IsNull ? null : new Collider(value); }
        set { sSetConnectedCollider(handle, value?.handle ?? default); NativeError.Check(); }
    }
}
