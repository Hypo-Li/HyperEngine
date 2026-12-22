namespace HyperEngine;

public class Material : Object, INativeObject<Material>
{
    internal Material(ObjectHandle handle) : base(handle) { }

    static string INativeObject<Material>.NativeClassName => "Material";
    static Material INativeObject<Material>.Create(ObjectHandle handle) => new(handle);
}
