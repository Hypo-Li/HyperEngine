#nullable enable

using System;
using System.Collections.Generic;

namespace HyperEngine;

internal static class ScriptInstanceTable
{
    private static readonly Dictionary<long, EntityScript> sInstances = [];
    private static long sNextId = 1;

    internal static void Clear()
    {
        sInstances.Clear();
    }

    internal static long Create(Type type, ObjectHandle owner, ReadOnlySpan<byte> fieldData)
    {
        try
        {
            var script = (EntityScript)Activator.CreateInstance(type)!;
            if (!Attach(script, owner))
            {
                Log.Write(LogLevel.Error, $"[CSharpBinding] {type.FullName} cannot be attached to the object that owns this script.");
                return 0;
            }
            ScriptFieldApplier.Apply(script, fieldData);

            long id = sNextId++;
            sInstances.Add(id, script);
            return id;
        }
        catch (Exception exception)
        {
            Log.Write(LogLevel.Error, $"[CSharpBinding] Create failed for {type.FullName}: {exception}");
            return 0;
        }
    }

    internal static void BeginPlay(ReadOnlySpan<long> ids)
    {
        Dispatch(ids, "OnBeginPlay", 0, static (script, _) => script.OnBeginPlay());
    }

    internal static void Tick(ReadOnlySpan<long> ids, float deltaTime)
    {
        Dispatch(ids, "OnTick", deltaTime, static (script, dt) => script.OnTick(dt));
    }

    internal static void FixedTick(ReadOnlySpan<long> ids, float fixedDeltaTime)
    {
        Dispatch(ids, "OnFixedTick", fixedDeltaTime, static (script, dt) => script.OnFixedTick(dt));
    }

    internal static void EndPlay(ReadOnlySpan<long> ids)
    {
        Dispatch(ids, "OnEndPlay", 0, static (script, _) => script.OnEndPlay());
        foreach (long id in ids)
            sInstances.Remove(id);
    }

    internal static void TriggerEvents(ReadOnlySpan<TriggerEventWire> events)
    {
        foreach (TriggerEventWire wire in events)
        {
            Invoke(wire.Instance, wire.Begin != 0 ? "OnTriggerEnter" : "OnTriggerExit", wire, static (script, e) =>
            {
                var self = new Collider(e.Self);
                var other = new Collider(e.Other);
                if (e.Begin != 0)
                    script.OnTriggerEnter(self, other);
                else
                    script.OnTriggerExit(self, other);
            });
        }
    }

    private static bool Attach(EntityScript script, ObjectHandle owner)
    {
        var executor = new ScriptExecutor(owner);
        if (!executor.Is<ScriptExecutor>())
            return false;

        script.Entity = executor.Entity;
        script.Owner = owner;
        return true;
    }

    private static void Dispatch<TArgument>(ReadOnlySpan<long> ids, string phase,
        TArgument argument, Action<EntityScript, TArgument> call)
    {
        foreach (long id in ids)
            Invoke(id, phase, argument, call);
    }

    private static void Invoke<TArgument>(long id, string phase,
        TArgument argument, Action<EntityScript, TArgument> call)
    {
        if (!sInstances.TryGetValue(id, out EntityScript? script))
            return;
        NativeError.Clear();
        try
        {
            call(script, argument);
        }
        catch (Exception exception)
        {
            Log.Write(LogLevel.Error,
                $"[CSharpBinding] {phase} failed in {script.GetType().FullName} (instance {id}): {exception}");
        }
    }
}
