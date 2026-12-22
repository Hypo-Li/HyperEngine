namespace HyperEngine;

public sealed unsafe class Transform : Object, INativeObject<Transform>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, double3> sGetLocalPosition =
        (delegate* unmanaged[Cdecl]<ObjectHandle, double3>)NativeBindings.Get("Transform.GetLocalPosition");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, double3, void> sSetLocalPosition =
        (delegate* unmanaged[Cdecl]<ObjectHandle, double3, void>)NativeBindings.Get("Transform.SetLocalPosition");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, double3> sGetWorldPosition =
        (delegate* unmanaged[Cdecl]<ObjectHandle, double3>)NativeBindings.Get("Transform.GetWorldPosition");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, double3, void> sSetWorldPosition =
        (delegate* unmanaged[Cdecl]<ObjectHandle, double3, void>)NativeBindings.Get("Transform.SetWorldPosition");

    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, Quaternion> sGetLocalRotation =
        (delegate* unmanaged[Cdecl]<ObjectHandle, Quaternion>)NativeBindings.Get("Transform.GetLocalRotation");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, Quaternion, void> sSetLocalRotation =
        (delegate* unmanaged[Cdecl]<ObjectHandle, Quaternion, void>)NativeBindings.Get("Transform.SetLocalRotation");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, Quaternion> sGetWorldRotation =
        (delegate* unmanaged[Cdecl]<ObjectHandle, Quaternion>)NativeBindings.Get("Transform.GetWorldRotation");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, Quaternion, void> sSetWorldRotation =
        (delegate* unmanaged[Cdecl]<ObjectHandle, Quaternion, void>)NativeBindings.Get("Transform.SetWorldRotation");

    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3> sGetLocalScale =
        (delegate* unmanaged[Cdecl]<ObjectHandle, float3>)NativeBindings.Get("Transform.GetLocalScale");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, void> sSetLocalScale =
        (delegate* unmanaged[Cdecl]<ObjectHandle, float3, void>)NativeBindings.Get("Transform.SetLocalScale");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3> sGetWorldScale =
        (delegate* unmanaged[Cdecl]<ObjectHandle, float3>)NativeBindings.Get("Transform.GetWorldScale");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, void> sSetWorldScale =
        (delegate* unmanaged[Cdecl]<ObjectHandle, float3, void>)NativeBindings.Get("Transform.SetWorldScale");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, byte> sSetSocketName =
        (delegate* unmanaged[Cdecl]<ObjectHandle, nint, byte>)NativeBindings.Get("Transform.SetSocketName");

    internal Transform(ObjectHandle handle) : base(handle) { }

    static string INativeObject<Transform>.NativeClassName => "Transform";
    static Transform INativeObject<Transform>.Create(ObjectHandle handle) => new(handle);

    public double3 LocalPosition
    {
        get => NativeError.Checked(sGetLocalPosition(handle));
        set
        {
            sSetLocalPosition(handle, value);
            NativeError.Check();
        }
    }

    public double3 WorldPosition
    {
        get => NativeError.Checked(sGetWorldPosition(handle));
        set
        {
            sSetWorldPosition(handle, value);
            NativeError.Check();
        }
    }

    public Quaternion LocalRotation
    {
        get => NativeError.Checked(sGetLocalRotation(handle));
        set
        {
            sSetLocalRotation(handle, value);
            NativeError.Check();
        }
    }

    public Quaternion WorldRotation
    {
        get => NativeError.Checked(sGetWorldRotation(handle));
        set
        {
            sSetWorldRotation(handle, value);
            NativeError.Check();
        }
    }

    public float3 LocalScale
    {
        get => NativeError.Checked(sGetLocalScale(handle));
        set
        {
            sSetLocalScale(handle, value);
            NativeError.Check();
        }
    }

    public float3 WorldScale
    {
        get => NativeError.Checked(sGetWorldScale(handle));
        set
        {
            sSetWorldScale(handle, value);
            NativeError.Check();
        }
    }

    public bool SetSocketName(HString name) =>
        NativeError.Checked(sSetSocketName(handle, name.Handle)) != 0;
}
