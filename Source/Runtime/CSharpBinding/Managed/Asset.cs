#nullable enable

using System;
using System.Runtime.InteropServices;

namespace HyperEngine;

public sealed unsafe class Asset : IEquatable<Asset>
{
    private static readonly delegate* unmanaged[Cdecl]<Guid, byte> sIsValid =
        (delegate* unmanaged[Cdecl]<Guid, byte>)NativeBindings.Get("Asset.IsValid");
    private static readonly delegate* unmanaged[Cdecl]<Guid, byte> sIsLoaded =
        (delegate* unmanaged[Cdecl]<Guid, byte>)NativeBindings.Get("Asset.IsLoaded");
    private static readonly delegate* unmanaged[Cdecl]<Guid, byte*> sGetPath =
        (delegate* unmanaged[Cdecl]<Guid, byte*>)NativeBindings.Get("Asset.GetPath");
    private static readonly delegate* unmanaged[Cdecl]<Guid, nint, ObjectHandle> sLoadRoot =
        (delegate* unmanaged[Cdecl]<Guid, nint, ObjectHandle>)NativeBindings.Get("Asset.LoadRoot");

    private readonly Guid mGuid;

    internal Asset(Guid guid)
    {
        mGuid = guid;
    }

    public Guid Guid => mGuid;

    public bool IsValid => sIsValid(mGuid) != 0;

    public bool IsLoaded => NativeError.Checked(sIsLoaded(mGuid)) != 0;

    public string Path
    {
        get
        {
            byte* path = sGetPath(mGuid);
            NativeError.Check();
            return Marshal.PtrToStringUTF8((nint)path) ?? "";
        }
    }

    public string Name
    {
        get
        {
            string path = Path;
            return path[(path.LastIndexOf('/') + 1)..];
        }
    }

    public T? Load<T>() where T : Object, INativeObject<T>
    {
        ObjectHandle root = NativeError.Checked(sLoadRoot(mGuid, NativeClass<T>.pointer));
        return root.IsNull ? null : T.Create(root);
    }

    public bool Equals(Asset? other) => other is not null && mGuid == other.mGuid;

    public override bool Equals(object? obj) => obj is Asset other && Equals(other);

    public override int GetHashCode() => mGuid.GetHashCode();

    public static bool operator ==(Asset? left, Asset? right) =>
        left is null ? right is null : left.Equals(right);

    public static bool operator !=(Asset? left, Asset? right) => !(left == right);
}
