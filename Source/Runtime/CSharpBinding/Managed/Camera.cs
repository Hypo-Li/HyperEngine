#nullable enable

namespace HyperEngine;

public sealed class Camera : Component, INativeObject<Camera>
{
    internal Camera(ObjectHandle handle) : base(handle) { }

    static string INativeObject<Camera>.NativeClassName => "Camera";
    static Camera INativeObject<Camera>.Create(ObjectHandle handle) => new(handle);
}
