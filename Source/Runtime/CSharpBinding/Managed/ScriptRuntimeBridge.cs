#nullable enable

using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace HyperEngine;

[StructLayout(LayoutKind.Sequential)]
public readonly struct TriggerEventWire
{
    public readonly long Instance;
    public readonly ObjectHandle Self;
    public readonly ObjectHandle Other;
    public readonly int Begin;
}

public static unsafe class ScriptRuntimeBridge
{
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static int Initialize(byte* assemblyPath, void* resolveFunction)
    {
        try
        {
            NativeBindings.Initialize(resolveFunction);
            ScriptInstanceTable.Clear();
            string path = Marshal.PtrToStringUTF8((nint)assemblyPath) ?? "";
            if (ScriptTypeRegistry.Load(path))
                return 0;
            Log.Write(LogLevel.Error, $"[CSharpBinding] No script type found in {path}");
            return 1;
        }
        catch (Exception exception)
        {
            string message = $"[CSharpBinding] Initialize failed: {exception}";
            try
            {
                Log.Write(LogLevel.Error, message);
            }
            catch
            {
                Console.Error.WriteLine(message);
            }
            return 2;
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static long Create(byte* assemblyName, byte* typeName, ObjectHandle owner, byte* fieldData, int fieldSize)
    {
        string requestedAssemblyName = Marshal.PtrToStringUTF8((nint)assemblyName) ?? "";
        string requestedTypeName = Marshal.PtrToStringUTF8((nint)typeName) ?? "";
        Type? scriptType = ScriptTypeRegistry.Find(requestedAssemblyName, requestedTypeName);
        if (scriptType is null)
        {
            Log.Write(LogLevel.Error,
                $"[CSharpBinding] No script type '{requestedTypeName}' found in assembly '{requestedAssemblyName}'.");
            return 0;
        }
        return ScriptInstanceTable.Create(scriptType, owner, new ReadOnlySpan<byte>(fieldData, fieldSize));
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static void BeginPlay(long* ids, int count)
    {
        ScriptInstanceTable.BeginPlay(new ReadOnlySpan<long>(ids, count));
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static void Tick(long* ids, int count, float deltaTime)
    {
        ScriptInstanceTable.Tick(new ReadOnlySpan<long>(ids, count), deltaTime);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static void FixedTick(long* ids, int count, float fixedDeltaTime)
    {
        ScriptInstanceTable.FixedTick(new ReadOnlySpan<long>(ids, count), fixedDeltaTime);
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static void EndPlay(long* ids, int count)
    {
        ScriptInstanceTable.EndPlay(new ReadOnlySpan<long>(ids, count));
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static void TriggerEvents(TriggerEventWire* events, int count)
    {
        ScriptInstanceTable.TriggerEvents(new ReadOnlySpan<TriggerEventWire>(events, count));
    }
}
