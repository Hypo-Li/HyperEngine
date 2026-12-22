#nullable enable

using System.Runtime.InteropServices;

namespace HyperEngine;

public sealed unsafe class Entity : Object, INativeObject<Entity>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle> sGetTransform =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle>)NativeBindings.Get("Entity.GetTransform");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle> sGetScene =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle>)NativeBindings.Get("Entity.GetScene");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int> sGetChildCount =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int>)NativeBindings.Get("Entity.GetChildCount");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, ObjectHandle> sGetChild =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, ObjectHandle>)NativeBindings.Get("Entity.GetChild");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte*> sGetName =
        (delegate* unmanaged[Cdecl]<ObjectHandle, byte*>)NativeBindings.Get("Entity.GetName");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, void> sSetName =
        (delegate* unmanaged[Cdecl]<ObjectHandle, nint, void>)NativeBindings.Get("Entity.SetName");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, ObjectHandle> sGetComponent =
        (delegate* unmanaged[Cdecl]<ObjectHandle, nint, ObjectHandle>)NativeBindings.Get("Entity.GetComponent");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, ObjectHandle> sAddComponent =
        (delegate* unmanaged[Cdecl]<ObjectHandle, nint, ObjectHandle>)NativeBindings.Get("Entity.AddComponent");

    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, byte> sRemoveComponent =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, byte>)NativeBindings.Get("Entity.RemoveComponent");

    private Transform? mTransform;

    internal Entity(ObjectHandle handle) : base(handle) { }

    static string INativeObject<Entity>.NativeClassName => "Entity";
    static Entity INativeObject<Entity>.Create(ObjectHandle handle) => new(handle);

    public Transform Transform => mTransform ??= new Transform(NativeError.Checked(sGetTransform(handle)));

    public Scene? Scene
    {
        get
        {
            ObjectHandle scene = NativeError.Checked(sGetScene(handle));
            return scene.IsNull ? null : new Scene(scene);
        }
    }

    public int ChildCount => NativeError.Checked(sGetChildCount(handle));

    public Entity? GetChild(int index)
    {
        ObjectHandle child = NativeError.Checked(sGetChild(handle, index));
        return child.IsNull ? null : new Entity(child);
    }

    public string Name
    {
        get
        {
            byte* name = sGetName(handle);
            NativeError.Check();
            return Marshal.PtrToStringUTF8((nint)name) ?? "";
        }
    }

    public void SetName(HString name)
    {
        sSetName(handle, name.Handle);
        NativeError.Check();
    }

    public T? GetComponent<T>() where T : Component, INativeObject<T>
    {
        ObjectHandle component = NativeError.Checked(sGetComponent(handle, NativeClass<T>.pointer));
        return component.IsNull ? null : T.Create(component);
    }

    public T? AddComponent<T>() where T : Component, INativeObject<T>
    {
        ObjectHandle component = NativeError.Checked(sAddComponent(handle, NativeClass<T>.pointer));
        return component.IsNull ? null : T.Create(component);
    }
    public bool RemoveComponent(Component component) =>
        NativeError.Checked(sRemoveComponent(handle, component.handle)) != 0;
}
