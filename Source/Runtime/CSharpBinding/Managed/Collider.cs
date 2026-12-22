#nullable enable
using System.Runtime.InteropServices;

namespace HyperEngine;

public enum MotionType { Static, Dynamic, Kinematic }
public enum PhysicsRadialFalloff : byte { Constant, Linear }

public unsafe class Collider : Component, INativeObject<Collider>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte> sIsTrigger = (delegate* unmanaged[Cdecl]<ObjectHandle, byte>)NativeBindings.Get("Collider.IsTrigger");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte, void> sSetTrigger = (delegate* unmanaged[Cdecl]<ObjectHandle, byte, void>)NativeBindings.Get("Collider.SetTrigger");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int> sGetMotionType = (delegate* unmanaged[Cdecl]<ObjectHandle, int>)NativeBindings.Get("Collider.GetMotionType");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, void> sSetMotionType = (delegate* unmanaged[Cdecl]<ObjectHandle, int, void>)NativeBindings.Get("Collider.SetMotionType");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte*> sGetLayer = (delegate* unmanaged[Cdecl]<ObjectHandle, byte*>)NativeBindings.Get("Collider.GetLayer");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, void> sSetLayer = (delegate* unmanaged[Cdecl]<ObjectHandle, nint, void>)NativeBindings.Get("Collider.SetLayer");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float> sGetLinearDamping = (delegate* unmanaged[Cdecl]<ObjectHandle, float>)NativeBindings.Get("Collider.GetLinearDamping");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float, void> sSetLinearDamping = (delegate* unmanaged[Cdecl]<ObjectHandle, float, void>)NativeBindings.Get("Collider.SetLinearDamping");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float> sGetAngularDamping = (delegate* unmanaged[Cdecl]<ObjectHandle, float>)NativeBindings.Get("Collider.GetAngularDamping");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float, void> sSetAngularDamping = (delegate* unmanaged[Cdecl]<ObjectHandle, float, void>)NativeBindings.Get("Collider.SetAngularDamping");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float> sGetMass = (delegate* unmanaged[Cdecl]<ObjectHandle, float>)NativeBindings.Get("Collider.GetMass");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float, void> sSetMass = (delegate* unmanaged[Cdecl]<ObjectHandle, float, void>)NativeBindings.Get("Collider.SetMass");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte> sGetOverrideMass = (delegate* unmanaged[Cdecl]<ObjectHandle, byte>)NativeBindings.Get("Collider.GetOverrideMass");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte, void> sSetOverrideMass = (delegate* unmanaged[Cdecl]<ObjectHandle, byte, void>)NativeBindings.Get("Collider.SetOverrideMass");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3> sGetCenter = (delegate* unmanaged[Cdecl]<ObjectHandle, float3>)NativeBindings.Get("Collider.GetCenter");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, double3, Quaternion, float, void> sMoveTo = (delegate* unmanaged[Cdecl]<ObjectHandle, double3, Quaternion, float, void>)NativeBindings.Get("Collider.MoveTo");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, double3> sGetWorldCenter = (delegate* unmanaged[Cdecl]<ObjectHandle, double3>)NativeBindings.Get("Collider.GetWorldCenter");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, void> sAddForce = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, void>)NativeBindings.Get("Collider.AddForce");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, double3, void> sAddForceAtPosition = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, double3, void>)NativeBindings.Get("Collider.AddForceAtPosition");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, float3, void> sAddForceAtLocalPosition = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, float3, void>)NativeBindings.Get("Collider.AddForceAtLocalPosition");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, void> sAddTorque = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, void>)NativeBindings.Get("Collider.AddTorque");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, byte, void> sAddImpulse = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, byte, void>)NativeBindings.Get("Collider.AddImpulse");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, double3, void> sAddImpulseAtPosition = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, double3, void>)NativeBindings.Get("Collider.AddImpulseAtPosition");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, double3, float, float, byte, byte, void> sAddRadialImpulse = (delegate* unmanaged[Cdecl]<ObjectHandle, double3, float, float, byte, byte, void>)NativeBindings.Get("Collider.AddRadialImpulse");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, void> sSetLinearVelocity = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, void>)NativeBindings.Get("Collider.SetLinearVelocity");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3> sGetLinearVelocity = (delegate* unmanaged[Cdecl]<ObjectHandle, float3>)NativeBindings.Get("Collider.GetLinearVelocity");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3, void> sSetAngularVelocity = (delegate* unmanaged[Cdecl]<ObjectHandle, float3, void>)NativeBindings.Get("Collider.SetAngularVelocity");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float3> sGetAngularVelocity = (delegate* unmanaged[Cdecl]<ObjectHandle, float3>)NativeBindings.Get("Collider.GetAngularVelocity");
    internal Collider(ObjectHandle handle) : base(handle) { }
    static string INativeObject<Collider>.NativeClassName => "Collider";
    static Collider INativeObject<Collider>.Create(ObjectHandle handle) => new(handle);
    public bool IsTrigger => NativeError.Checked(sIsTrigger(handle)) != 0;
    public void SetTrigger(bool value) { sSetTrigger(handle, value ? (byte)1 : (byte)0); NativeError.Check(); }
    public MotionType MotionType { get => (MotionType)NativeError.Checked(sGetMotionType(handle)); set { sSetMotionType(handle, (int)value); NativeError.Check(); } }
    public string Layer { get { byte* value = sGetLayer(handle); NativeError.Check(); return Marshal.PtrToStringUTF8((nint)value) ?? ""; } set => SetLayer(HString.Intern(value)); }
    public void SetLayer(HString value) { sSetLayer(handle, value.Handle); NativeError.Check(); }
    public float LinearDamping { get => NativeError.Checked(sGetLinearDamping(handle)); set { sSetLinearDamping(handle, value); NativeError.Check(); } }
    public float AngularDamping { get => NativeError.Checked(sGetAngularDamping(handle)); set { sSetAngularDamping(handle, value); NativeError.Check(); } }
    public float Mass { get => NativeError.Checked(sGetMass(handle)); set { sSetMass(handle, value); NativeError.Check(); } }
    public bool OverrideMass { get => NativeError.Checked(sGetOverrideMass(handle)) != 0; set { sSetOverrideMass(handle, value ? (byte)1 : (byte)0); NativeError.Check(); } }
    public float3 Center => NativeError.Checked(sGetCenter(handle));
    public void MoveTo(double3 worldPosition, Quaternion worldRotation, float deltaTime) { sMoveTo(handle, worldPosition, worldRotation, deltaTime); NativeError.Check(); }
    public double3 GetWorldCenter() => NativeError.Checked(sGetWorldCenter(handle));
    public void AddForce(float3 force) { sAddForce(handle, force); NativeError.Check(); }
    public void AddForceAtPosition(float3 force, double3 position) { sAddForceAtPosition(handle, force, position); NativeError.Check(); }
    public void AddForceAtLocalPosition(float3 force, float3 position) { sAddForceAtLocalPosition(handle, force, position); NativeError.Check(); }
    public void AddTorque(float3 torque) { sAddTorque(handle, torque); NativeError.Check(); }
    public void AddImpulseAtPosition(float3 impulse, double3 position) { sAddImpulseAtPosition(handle, impulse, position); NativeError.Check(); }
    public void SetLinearVelocity(float3 velocity) { sSetLinearVelocity(handle, velocity); NativeError.Check(); }
    public void SetAngularVelocity(float3 velocity) { sSetAngularVelocity(handle, velocity); NativeError.Check(); }
    public void AddImpulse(float3 impulse, bool velocityChange = false) { sAddImpulse(handle, impulse, velocityChange ? (byte)1 : (byte)0); NativeError.Check(); }
    public void AddRadialImpulse(double3 origin, float radius, float strength, PhysicsRadialFalloff falloff, bool velocityChange = false) { sAddRadialImpulse(handle, origin, radius, strength, (byte)falloff, velocityChange ? (byte)1 : (byte)0); NativeError.Check(); }
    public float3 GetLinearVelocity() => NativeError.Checked(sGetLinearVelocity(handle));
    public float3 GetAngularVelocity() => NativeError.Checked(sGetAngularVelocity(handle));
}

public sealed unsafe class SphereCollider : Collider, INativeObject<SphereCollider>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float> sGetRadius =
        (delegate* unmanaged[Cdecl]<ObjectHandle, float>)NativeBindings.Get("SphereCollider.GetRadius");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, float, void> sSetRadius =
        (delegate* unmanaged[Cdecl]<ObjectHandle, float, void>)NativeBindings.Get("SphereCollider.SetRadius");

    internal SphereCollider(ObjectHandle handle) : base(handle) { }
    static string INativeObject<SphereCollider>.NativeClassName => "SphereCollider";
    static SphereCollider INativeObject<SphereCollider>.Create(ObjectHandle handle) => new(handle);

    public float Radius
    {
        get => NativeError.Checked(sGetRadius(handle));
        set { sSetRadius(handle, value); NativeError.Check(); }
    }
}
