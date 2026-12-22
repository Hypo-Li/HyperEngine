using System;

namespace HyperEngine;

internal static unsafe class NativeClass
{
    private static readonly delegate* unmanaged[Cdecl]<byte*, nint> sFind =
        (delegate* unmanaged[Cdecl]<byte*, nint>)NativeBindings.Get("Class.Find");

    internal static nint Find(string name)
    {
        byte[] utf8Name = NativeBindings.ToUtf8(name);
        fixed (byte* namePointer = utf8Name)
        {
            nint clazz = sFind(namePointer);
            if (clazz == 0)
                throw new InvalidOperationException($"Native class '{name}' is not registered.");
            return clazz;
        }
    }
}

internal static class NativeClass<T> where T : Object, INativeObject<T>
{
    internal static readonly nint pointer = NativeClass.Find(T.NativeClassName);
}
