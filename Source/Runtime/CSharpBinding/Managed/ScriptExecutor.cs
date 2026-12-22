namespace HyperEngine;

internal sealed class ScriptExecutor : Component, INativeObject<ScriptExecutor>
{
    internal ScriptExecutor(ObjectHandle handle) : base(handle) { }

    static string INativeObject<ScriptExecutor>.NativeClassName => "ScriptExecutor";
    static ScriptExecutor INativeObject<ScriptExecutor>.Create(ObjectHandle handle) => new(handle);
}
