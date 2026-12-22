using System;
using System.Text;

namespace HyperEngine;

internal static unsafe class NativeBindings
{
    private static delegate* unmanaged[Cdecl]<byte*, void*> sResolve;

    internal static void Initialize(void* resolveFunction)
    {
        sResolve = (delegate* unmanaged[Cdecl]<byte*, void*>)resolveFunction;
    }

    internal static void* Get(string name)
    {
        if (sResolve == null)
            throw new InvalidOperationException($"Native binding '{name}' was requested before NativeBindings.Initialize.");

        byte[] utf8Name = ToUtf8(name);
        fixed (byte* namePointer = utf8Name)
        {
            void* function = sResolve(namePointer);
            if (function == null)
                throw new EntryPointNotFoundException($"Native binding '{name}' is not registered.");
            return function;
        }
    }

    internal static byte[] ToUtf8(string value) => Encoding.UTF8.GetBytes(value + "\0");
}
