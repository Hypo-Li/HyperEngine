namespace HyperEngine;

public sealed class StaticMesh : Mesh, INativeObject<StaticMesh>
{
    internal StaticMesh(ObjectHandle handle) : base(handle) { }

    static string INativeObject<StaticMesh>.NativeClassName => "StaticMesh";
    static StaticMesh INativeObject<StaticMesh>.Create(ObjectHandle handle) => new(handle);
}
