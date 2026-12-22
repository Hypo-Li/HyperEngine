#nullable enable

using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using System.Runtime.Loader;

namespace HyperEngine;

internal static class ScriptTypeRegistry
{
    private sealed class ScriptLoadContext : AssemblyLoadContext
    {
        private readonly Assembly mEngineAssembly;

        internal ScriptLoadContext(Assembly engineAssembly) : base("CSharpBinding.Script", isCollectible: true)
        {
            mEngineAssembly = engineAssembly;
        }

        protected override Assembly? Load(AssemblyName assemblyName) =>
            string.Equals(assemblyName.Name, mEngineAssembly.GetName().Name, StringComparison.OrdinalIgnoreCase)
                ? mEngineAssembly : null;
    }

    private static readonly Dictionary<string, Type> sTypes = new(StringComparer.Ordinal);
    private static ScriptLoadContext? sContext;
    private static string sAssemblyName = "";

    internal static bool Load(string assemblyPath)
    {
        Unload();

        var context = new ScriptLoadContext(typeof(EntityScript).Assembly);
        try
        {
            Assembly assembly = context.LoadFromAssemblyPath(assemblyPath);
            sAssemblyName = assembly.GetName().Name ?? "";
            foreach (Type type in assembly.GetTypes()
                .Where(type => !type.IsAbstract && typeof(EntityScript).IsAssignableFrom(type)))
            {
                sTypes[(type.FullName ?? type.Name).Replace('+', '.')] = type;
            }
        }
        catch
        {
            Unload(context);
            throw;
        }

        if (sTypes.Count == 0)
        {
            Unload(context);
            return false;
        }

        sContext = context;
        return true;
    }

    internal static Type? Find(string assemblyName, string typeName)
    {
        if (!string.IsNullOrEmpty(assemblyName) && !string.Equals(assemblyName, sAssemblyName, StringComparison.Ordinal))
            return null;
        return sTypes.GetValueOrDefault(typeName);
    }

    private static void Unload()
    {
        ScriptLoadContext? previous = sContext;
        sContext = null;
        Unload(previous);
    }

    private static void Unload(ScriptLoadContext? context)
    {
        sTypes.Clear();
        sAssemblyName = "";
        context?.Unload();
    }
}
