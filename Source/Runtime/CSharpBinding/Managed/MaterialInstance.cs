#nullable enable

using System;
using System.Diagnostics.CodeAnalysis;

namespace HyperEngine;

public sealed unsafe class MaterialInstance : Material, INativeObject<MaterialInstance>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle> sGetTemplate =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle>)NativeBindings.Get("MaterialInstance.GetTemplate");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, byte> sSetTemplate =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, byte>)NativeBindings.Get("MaterialInstance.SetTemplate");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, byte> sIsParameterOverrideEnabled =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, byte>)NativeBindings.Get("MaterialInstance.IsParameterOverrideEnabled");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, byte, void> sSetParameterOverrideEnabled =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, byte, void>)NativeBindings.Get("MaterialInstance.SetParameterOverrideEnabled");

    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, byte, byte> sSetParameterOverriddenValueBool =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, byte, byte>)NativeBindings.Get("MaterialInstance.SetParameterOverriddenValueBool");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, int, byte> sSetParameterOverriddenValueInt =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, int, byte>)NativeBindings.Get("MaterialInstance.SetParameterOverriddenValueInt");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, float, byte> sSetParameterOverriddenValueFloat =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, float, byte>)NativeBindings.Get("MaterialInstance.SetParameterOverriddenValueFloat");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, float2, byte> sSetParameterOverriddenValueFloat2 =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, float2, byte>)NativeBindings.Get("MaterialInstance.SetParameterOverriddenValueFloat2");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, float3, byte> sSetParameterOverriddenValueFloat3 =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, float3, byte>)NativeBindings.Get("MaterialInstance.SetParameterOverriddenValueFloat3");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, float4, byte> sSetParameterOverriddenValueFloat4 =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, float4, byte>)NativeBindings.Get("MaterialInstance.SetParameterOverriddenValueFloat4");

    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, byte*, byte> sGetParameterEffectiveValueBool =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, byte*, byte>)NativeBindings.Get("MaterialInstance.GetParameterEffectiveValueBool");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, int*, byte> sGetParameterEffectiveValueInt =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, int*, byte>)NativeBindings.Get("MaterialInstance.GetParameterEffectiveValueInt");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, float*, byte> sGetParameterEffectiveValueFloat =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, float*, byte>)NativeBindings.Get("MaterialInstance.GetParameterEffectiveValueFloat");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, float2*, byte> sGetParameterEffectiveValueFloat2 =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, float2*, byte>)NativeBindings.Get("MaterialInstance.GetParameterEffectiveValueFloat2");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, float3*, byte> sGetParameterEffectiveValueFloat3 =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, float3*, byte>)NativeBindings.Get("MaterialInstance.GetParameterEffectiveValueFloat3");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, int, float4*, byte> sGetParameterEffectiveValueFloat4 =
        (delegate* unmanaged[Cdecl]<ObjectHandle, int, float4*, byte>)NativeBindings.Get("MaterialInstance.GetParameterEffectiveValueFloat4");

    internal MaterialInstance(ObjectHandle handle) : base(handle) { }

    static string INativeObject<MaterialInstance>.NativeClassName => "MaterialInstance";
    static MaterialInstance INativeObject<MaterialInstance>.Create(ObjectHandle handle) => new(handle);

    [DisallowNull]
    public MaterialTemplate? Template
    {
        get
        {
            ObjectHandle materialTemplate = NativeError.Checked(sGetTemplate(handle));
            return materialTemplate.IsNull ? null : new MaterialTemplate(materialTemplate);
        }
        set
        {
            if (value is null)
                throw new ArgumentNullException(nameof(value), "A material instance needs a material template.");
            if (NativeError.Checked(sSetTemplate(handle, value.handle)) == 0)
                throw new InvalidOperationException("The material template is not valid.");
        }
    }

    public bool IsParameterOverrideEnabled(int index) =>
        NativeError.Checked(sIsParameterOverrideEnabled(handle, index)) != 0;

    public void SetParameterOverrideEnabled(int index, bool enabled)
    {
        sSetParameterOverrideEnabled(handle, index, enabled ? (byte)1 : (byte)0);
        NativeError.Check();
    }

    public bool SetParameterOverriddenValue(int index, bool value) =>
        NativeError.Checked(sSetParameterOverriddenValueBool(handle, index, value ? (byte)1 : (byte)0)) != 0;

    public bool SetParameterOverriddenValue(int index, int value) =>
        NativeError.Checked(sSetParameterOverriddenValueInt(handle, index, value)) != 0;

    public bool SetParameterOverriddenValue(int index, float value) =>
        NativeError.Checked(sSetParameterOverriddenValueFloat(handle, index, value)) != 0;

    public bool SetParameterOverriddenValue(int index, float2 value) =>
        NativeError.Checked(sSetParameterOverriddenValueFloat2(handle, index, value)) != 0;

    public bool SetParameterOverriddenValue(int index, float3 value) =>
        NativeError.Checked(sSetParameterOverriddenValueFloat3(handle, index, value)) != 0;

    public bool SetParameterOverriddenValue(int index, float4 value) =>
        NativeError.Checked(sSetParameterOverriddenValueFloat4(handle, index, value)) != 0;

    public bool GetParameterEffectiveValue(int index, out bool value)
    {
        byte result = 0;
        bool found = NativeError.Checked(sGetParameterEffectiveValueBool(handle, index, &result)) != 0;
        value = result != 0;
        return found;
    }

    public bool GetParameterEffectiveValue(int index, out int value)
    {
        int result = 0;
        bool found = NativeError.Checked(sGetParameterEffectiveValueInt(handle, index, &result)) != 0;
        value = result;
        return found;
    }

    public bool GetParameterEffectiveValue(int index, out float value)
    {
        float result = 0;
        bool found = NativeError.Checked(sGetParameterEffectiveValueFloat(handle, index, &result)) != 0;
        value = result;
        return found;
    }

    public bool GetParameterEffectiveValue(int index, out float2 value)
    {
        float2 result = default;
        bool found = NativeError.Checked(sGetParameterEffectiveValueFloat2(handle, index, &result)) != 0;
        value = result;
        return found;
    }

    public bool GetParameterEffectiveValue(int index, out float3 value)
    {
        float3 result = default;
        bool found = NativeError.Checked(sGetParameterEffectiveValueFloat3(handle, index, &result)) != 0;
        value = result;
        return found;
    }

    public bool GetParameterEffectiveValue(int index, out float4 value)
    {
        float4 result = default;
        bool found = NativeError.Checked(sGetParameterEffectiveValueFloat4(handle, index, &result)) != 0;
        value = result;
        return found;
    }
}
