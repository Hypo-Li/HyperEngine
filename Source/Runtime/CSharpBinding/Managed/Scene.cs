#nullable enable

using System;

namespace HyperEngine;

public readonly struct RaycastHit
{
    public Collider Collider { get; }
    public double3 Position { get; }
    public float3 Normal { get; }
    public float Distance { get; }
    internal RaycastHit(Collider collider, double3 position, float3 normal, float distance) =>
        (Collider, Position, Normal, Distance) = (collider, position, normal, distance);
}

public sealed unsafe class Scene : Object, INativeObject<Scene>
{
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, ObjectHandle> sCreateEntity =
        (delegate* unmanaged[Cdecl]<ObjectHandle, nint, ObjectHandle>)NativeBindings.Get("Scene.CreateEntity");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, byte, byte> sDestroyEntity =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, byte, byte>)NativeBindings.Get("Scene.DestroyEntity");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, ObjectHandle> sFindEntity =
        (delegate* unmanaged[Cdecl]<ObjectHandle, nint, ObjectHandle>)NativeBindings.Get("Scene.FindEntity");

    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, nint, ObjectHandle, ObjectHandle> sCreateObject =
        (delegate* unmanaged[Cdecl]<ObjectHandle, nint, ObjectHandle, ObjectHandle>)NativeBindings.Get("Scene.CreateObject");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, byte> sReleaseObject =
        (delegate* unmanaged[Cdecl]<ObjectHandle, ObjectHandle, byte>)NativeBindings.Get("Scene.ReleaseObject");

    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, double3, double3, uint, byte, ObjectHandle*, int, ObjectHandle*, int, ObjectHandle*, double3*, float3*, float*, byte> sRaycast =
        (delegate* unmanaged[Cdecl]<ObjectHandle, double3, double3, uint, byte, ObjectHandle*, int, ObjectHandle*, int, ObjectHandle*, double3*, float3*, float*, byte>)NativeBindings.Get("Scene.Raycast");
    private static readonly delegate* unmanaged[Cdecl]<ObjectHandle, double3, float, uint, byte, ObjectHandle*, int, ObjectHandle*, int, ObjectHandle*, int, int> sOverlapSphere =
        (delegate* unmanaged[Cdecl]<ObjectHandle, double3, float, uint, byte, ObjectHandle*, int, ObjectHandle*, int, ObjectHandle*, int, int>)NativeBindings.Get("Scene.OverlapSphere");

    internal Scene(ObjectHandle handle) : base(handle) { }

    static string INativeObject<Scene>.NativeClassName => "Scene";
    static Scene INativeObject<Scene>.Create(ObjectHandle handle) => new(handle);

    public Entity CreateEntity(HString name)
    {
        return new Entity(NativeError.Checked(sCreateEntity(handle, name.Handle)));
    }

    public bool DestroyEntity(Entity entity, bool destroyChildren = false)
    {
        return NativeError.Checked(sDestroyEntity(handle, entity.handle, destroyChildren ? (byte)1 : (byte)0)) != 0;
    }

    public T? CreateObject<T>(EntityScript? owner = null) where T : Object, INativeObject<T>
    {
        ObjectHandle scope = default;
        if (owner is not null)
        {
            if (owner.Owner.IsNull)
                throw new InvalidOperationException("A script cannot own objects before it is attached to an entity.");
            scope = owner.Owner;
        }

        ObjectHandle created = NativeError.Checked(sCreateObject(handle, NativeClass<T>.pointer, scope));
        return created.IsNull ? null : T.Create(created);
    }

    public bool ReleaseObject(Object obj) =>
        NativeError.Checked(sReleaseObject(handle, obj.handle)) != 0;

    public Entity? FindEntity(HString name)
    {
        ObjectHandle entity = NativeError.Checked(sFindEntity(handle, name.Handle));
        return entity.IsNull ? null : new Entity(entity);
    }

    private static ObjectHandle[] GetHandles<T>(T[]? objects) where T : Object
    {
        if (objects is null) return Array.Empty<ObjectHandle>();
        ObjectHandle[] handles = new ObjectHandle[objects.Length];
        for (int i = 0; i < objects.Length; ++i) handles[i] = objects[i].handle;
        return handles;
    }

    public bool Raycast(double3 start, double3 end, out RaycastHit hit, uint layerMask = uint.MaxValue,
        bool includeTriggers = false, Entity[]? ignoredEntities = null, Collider[]? ignoredColliders = null)
    {
        ObjectHandle[] entities = GetHandles(ignoredEntities), colliders = GetHandles(ignoredColliders);
        ObjectHandle collider = default; double3 position = default; float3 normal = default; float distance = 0;
        fixed (ObjectHandle* ep = entities, cp = colliders)
        {
            bool found = NativeError.Checked(sRaycast(handle, start, end, layerMask, includeTriggers ? (byte)1 : (byte)0,
                ep, entities.Length, cp, colliders.Length, &collider, &position, &normal, &distance)) != 0;
            hit = found ? new RaycastHit(new Collider(collider), position, normal, distance) : default;
            return found;
        }
    }

    public Collider[] OverlapSphere(double3 center, float radius, uint layerMask = uint.MaxValue,
        bool includeTriggers = false, Entity[]? ignoredEntities = null, Collider[]? ignoredColliders = null)
    {
        ObjectHandle[] entities = GetHandles(ignoredEntities), colliders = GetHandles(ignoredColliders);
        fixed (ObjectHandle* ep = entities, cp = colliders)
        {
            int count = NativeError.Checked(sOverlapSphere(handle, center, radius, layerMask, includeTriggers ? (byte)1 : (byte)0,
                ep, entities.Length, cp, colliders.Length, null, 0));
            ObjectHandle[] handles = new ObjectHandle[count];
            fixed (ObjectHandle* output = handles)
                count = NativeError.Checked(sOverlapSphere(handle, center, radius, layerMask, includeTriggers ? (byte)1 : (byte)0,
                    ep, entities.Length, cp, colliders.Length, output, handles.Length));
            count = Math.Min(count, handles.Length);
            Collider[] result = new Collider[count];
            for (int i = 0; i < count; ++i) result[i] = new Collider(handles[i]);
            return result;
        }
    }
}
