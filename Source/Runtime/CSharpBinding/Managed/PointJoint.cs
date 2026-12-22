namespace HyperEngine;

public sealed unsafe class PointJoint : Joint, INativeObject<PointJoint>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3> sGetAnchor = (delegate* unmanaged[Cdecl]<ObjectHandle, float3>)NativeBindings.Get("PointJoint.GetAnchor");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, void> sSetAnchor = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, void>)NativeBindings.Get("PointJoint.SetAnchor");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3> sGetConnectedAnchor = (delegate* unmanaged[Cdecl]<ObjectHandle, float3>)NativeBindings.Get("PointJoint.GetConnectedAnchor");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, void> sSetConnectedAnchor = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, void>)NativeBindings.Get("PointJoint.SetConnectedAnchor");
    internal PointJoint(ObjectHandle handle) : base(handle) { }
    static string INativeObject<PointJoint>.NativeClassName => "PointJoint";
    static PointJoint INativeObject<PointJoint>.Create(ObjectHandle handle) => new(handle);
    public float3 Anchor { get => NativeError.Checked(sGetAnchor(handle)); set { sSetAnchor(handle, value); NativeError.Check(); } }
    public float3 ConnectedAnchor { get => NativeError.Checked(sGetConnectedAnchor(handle)); set { sSetConnectedAnchor(handle, value); NativeError.Check(); } }
}
