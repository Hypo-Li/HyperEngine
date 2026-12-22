namespace HyperEngine;

public enum InputActionState : byte
{
    None,
    Started,
    Ongoing,
    Triggered,
    Ended,
}

public static unsafe class Input
{
    private static readonly delegate* unmanaged[Cdecl]<nint, byte> sGetActionState =
        (delegate* unmanaged[Cdecl]<nint, byte>)NativeBindings.Get("Input.GetActionState");
    private static readonly delegate* unmanaged[Cdecl]<nint, float> sGetActionHeldDuration =
        (delegate* unmanaged[Cdecl]<nint, float>)NativeBindings.Get("Input.GetActionHeldDuration");
    private static readonly delegate* unmanaged[Cdecl]<nint, float> sGetAxis1D =
        (delegate* unmanaged[Cdecl]<nint, float>)NativeBindings.Get("Input.GetAxis1D");
    private static readonly delegate* unmanaged[Cdecl]<nint, float2*, byte> sGetAxis2D =
        (delegate* unmanaged[Cdecl]<nint, float2*, byte>)NativeBindings.Get("Input.GetAxis2D");

    public static InputActionState GetActionState(HString name) =>
        (InputActionState)sGetActionState(name.Handle);

    public static float GetActionHeldDuration(HString name) =>
        sGetActionHeldDuration(name.Handle);

    public static float GetAxis1D(HString name) =>
        sGetAxis1D(name.Handle);

    public static float2 GetAxis2D(HString name)
    {
        float2 value = default;
        sGetAxis2D(name.Handle, &value);
        return value;
    }
}
