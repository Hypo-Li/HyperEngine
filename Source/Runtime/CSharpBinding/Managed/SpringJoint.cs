namespace HyperEngine;

public sealed unsafe class SpringJoint : Joint, INativeObject<SpringJoint>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3> sGetAnchor = (delegate* unmanaged[Cdecl]<ObjectHandle, float3>)NativeBindings.Get("SpringJoint.GetAnchor");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, void> sSetAnchor = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, void>)NativeBindings.Get("SpringJoint.SetAnchor");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3> sGetConnectedAnchor = (delegate* unmanaged[Cdecl]<ObjectHandle, float3>)NativeBindings.Get("SpringJoint.GetConnectedAnchor");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, void> sSetConnectedAnchor = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, void>)NativeBindings.Get("SpringJoint.SetConnectedAnchor");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float> sGetMinDistance = (delegate* unmanaged[Cdecl]<ObjectHandle, float>)NativeBindings.Get("SpringJoint.GetMinDistance");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float, void> sSetMinDistance = (delegate* unmanaged[Cdecl]<ObjectHandle, float, void>)NativeBindings.Get("SpringJoint.SetMinDistance");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float> sGetMaxDistance = (delegate* unmanaged[Cdecl]<ObjectHandle, float>)NativeBindings.Get("SpringJoint.GetMaxDistance");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float, void> sSetMaxDistance = (delegate* unmanaged[Cdecl]<ObjectHandle, float, void>)NativeBindings.Get("SpringJoint.SetMaxDistance");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float> sGetSpringFrequency = (delegate* unmanaged[Cdecl]<ObjectHandle, float>)NativeBindings.Get("SpringJoint.GetSpringFrequency");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float, void> sSetSpringFrequency = (delegate* unmanaged[Cdecl]<ObjectHandle, float, void>)NativeBindings.Get("SpringJoint.SetSpringFrequency");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float> sGetSpringDamping = (delegate* unmanaged[Cdecl]<ObjectHandle, float>)NativeBindings.Get("SpringJoint.GetSpringDamping");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float, void> sSetSpringDamping = (delegate* unmanaged[Cdecl]<ObjectHandle, float, void>)NativeBindings.Get("SpringJoint.SetSpringDamping");
    internal SpringJoint(ObjectHandle handle) : base(handle) { }
    static string INativeObject<SpringJoint>.NativeClassName => "SpringJoint";
    static SpringJoint INativeObject<SpringJoint>.Create(ObjectHandle handle) => new(handle);
    public float3 Anchor { get => NativeError.Checked(sGetAnchor(handle)); set { sSetAnchor(handle, value); NativeError.Check(); } }
    public float3 ConnectedAnchor { get => NativeError.Checked(sGetConnectedAnchor(handle)); set { sSetConnectedAnchor(handle, value); NativeError.Check(); } }
    public float MinDistance { get => NativeError.Checked(sGetMinDistance(handle)); set { sSetMinDistance(handle, value); NativeError.Check(); } }
    public float MaxDistance { get => NativeError.Checked(sGetMaxDistance(handle)); set { sSetMaxDistance(handle, value); NativeError.Check(); } }
    public float SpringFrequency { get => NativeError.Checked(sGetSpringFrequency(handle)); set { sSetSpringFrequency(handle, value); NativeError.Check(); } }
    public float SpringDamping { get => NativeError.Checked(sGetSpringDamping(handle)); set { sSetSpringDamping(handle, value); NativeError.Check(); } }
}
