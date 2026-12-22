using System;

namespace HyperEngine;

public readonly unsafe struct HString
{
    internal readonly nint Handle;

    private static readonly delegate* unmanaged[Cdecl]<byte*, nint> sIntern =
        (delegate* unmanaged[Cdecl]<byte*, nint>)NativeBindings.Get("HString.Intern");

    private HString(nint handle)
    {
        Handle = handle;
    }

    public static HString Intern(string value)
    {
        ArgumentNullException.ThrowIfNull(value);
        byte[] utf8 = NativeBindings.ToUtf8(value);
        fixed (byte* pointer = utf8)
        {
            return new HString(sIntern(pointer));
        }
    }

    public bool IsValid => Handle != 0;
}
