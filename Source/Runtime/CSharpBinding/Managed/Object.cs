#nullable enable

using System;
using System.Runtime.InteropServices;

namespace HyperEngine;

[StructLayout(LayoutKind.Sequential)]
public readonly struct ObjectHandle : IEquatable<ObjectHandle>
{
    internal readonly nint clazz;
    internal readonly uint slot;
    internal readonly uint generation;

    internal ObjectHandle(nint clazz, uint slot, uint generation)
    {
        this.clazz = clazz;
        this.slot = slot;
        this.generation = generation;
    }

    internal bool IsNull => clazz == 0;

    public bool Equals(ObjectHandle other) =>
        clazz == other.clazz && slot == other.slot && generation == other.generation;

    public override bool Equals(object? obj) => obj is ObjectHandle other && Equals(other);

    public override int GetHashCode() => HashCode.Combine(clazz, slot, generation);
}

public interface INativeObject<TSelf> where TSelf : Object, INativeObject<TSelf>
{
    static abstract string NativeClassName { get; }
    static abstract TSelf Create(ObjectHandle handle);
}

public abstract unsafe class Object : IEquatable<Object>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, byte> sIsValid =
        (delegate* unmanaged[Cdecl]<ObjectHandle, byte>)NativeBindings.Get("Object.IsValid");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, byte> sIsA =
        (delegate* unmanaged[Cdecl]<ObjectHandle, nint, byte>)NativeBindings.Get("Object.IsA");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, Guid> sGetGuid =
        (delegate* unmanaged[Cdecl]<ObjectHandle, Guid>)NativeBindings.Get("Object.GetGuid");

    internal readonly ObjectHandle handle;

    protected Object(ObjectHandle handle)
    {
        this.handle = handle;
    }

    public bool Equals(Object? other) => other is not null && handle.Equals(other.handle);

    public override bool Equals(object? obj) => obj is Object other && Equals(other);

    public override int GetHashCode() => handle.GetHashCode();

    public static bool operator ==(Object? left, Object? right) =>
        left is null ? right is null : left.Equals(right);

    public static bool operator !=(Object? left, Object? right) => !(left == right);

    public bool IsValid => sIsValid(handle) != 0;

    public Guid Guid => NativeError.Checked(sGetGuid(handle));

    public bool Is<T>() where T : Object, INativeObject<T> =>
        sIsA(handle, NativeClass<T>.pointer) != 0;

    public T? As<T>() where T : Object, INativeObject<T> =>
        Is<T>() ? T.Create(handle) : null;
}
