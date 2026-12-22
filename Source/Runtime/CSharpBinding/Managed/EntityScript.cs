#nullable enable

namespace HyperEngine;

public abstract class EntityScript
{
    public Entity Entity { get; internal set; } = null!;

    internal ObjectHandle Owner { get; set; }

    public virtual void OnBeginPlay() { }
    public virtual void OnTick(float deltaTime) { }
    public virtual void OnFixedTick(float fixedDeltaTime) { }
    public virtual void OnEndPlay() { }
    public virtual void OnTriggerEnter(Collider self, Collider other) { }
    public virtual void OnTriggerExit(Collider self, Collider other) { }
}
