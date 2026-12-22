#nullable enable

namespace HyperEngine;

public unsafe class Component : Object, INativeObject<Component>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle> sGetEntity =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle>)NativeBindings.Get("Component.GetEntity");

    internal Component(ObjectHandle handle) : base(handle) { }

    static string INativeObject<Component>.NativeClassName => "Component";
    static Component INativeObject<Component>.Create(ObjectHandle handle) => new(handle);

    public Entity Entity => new(NativeError.Checked(sGetEntity(handle)));
}
