#nullable enable

namespace HyperEngine;

public static unsafe class AssetManager
{
    private static readonly delegate* unmanaged[Cdecl]<byte*, Guid> sFindByPath =
        (delegate* unmanaged[Cdecl]<byte*, Guid>)NativeBindings.Get("AssetManager.FindByPath");

    public static Asset? Find(string path)
    {
        byte[] utf8Path = NativeBindings.ToUtf8(path);
        Guid guid;
        fixed (byte* pathPointer = utf8Path)
        {
            guid = sFindByPath(pathPointer);
        }
        return guid.IsValid ? new Asset(guid) : null;
    }

    public static Asset? Find(Guid guid)
    {
        var asset = new Asset(guid);
        return asset.IsValid ? asset : null;
    }

    public static T? Load<T>(string path) where T : Object, INativeObject<T>
    {
        return Find(path)?.Load<T>();
    }
}
