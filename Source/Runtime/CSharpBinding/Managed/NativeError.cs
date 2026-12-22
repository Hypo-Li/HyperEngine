using System;
using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace HyperEngine;

internal static unsafe class NativeError
{
    private static readonly void** sFailureSlot =
        ((delegate* unmanaged[Cdecl]<void**>)NativeBindings.Get("Binding.GetFailureSlot"))();
    private static readonly delegate* unmanaged[Cdecl]<void*, byte*> sGetFunctionName =
        (delegate* unmanaged[Cdecl]<void*, byte*>)NativeBindings.Get("Binding.GetFunctionName");

    [Conditional("DEBUG")]
    internal static void Clear()
    {
        *sFailureSlot = null;
    }

    [Conditional("DEBUG")]
    internal static void Check()
    {
        void* function = *sFailureSlot;
        if (function == null)
            return;

        *sFailureSlot = null;
        string name = Marshal.PtrToStringUTF8((nint)sGetFunctionName(function)) ?? "<unknown>";
        throw new InvalidOperationException(
            $"Native binding '{name}' was called with a destroyed or mismatched object.");
    }

    [MethodImpl(MethodImplOptions.AggressiveInlining)]
    internal static T Checked<T>(T value)
    {
        Check();
        return value;
    }
}
