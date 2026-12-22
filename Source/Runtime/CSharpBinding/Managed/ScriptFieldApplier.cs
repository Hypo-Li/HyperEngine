#nullable enable

using System;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

namespace HyperEngine;

internal static class ScriptFieldApplier
{
    private enum WireTag : byte
    {
        Bool,
        Int,
        Float,
        Double,
        String,
        Float2,
        Float3,
        Float4,
        Double3,
        Enum,
    }

    internal static void Apply(EntityScript script, ReadOnlySpan<byte> data)
    {
        if (data.IsEmpty)
            return;

        Type scriptType = script.GetType();
        int cursor = 0;
        int count = Read<int>(data, ref cursor);
        for (int index = 0; index < count; ++index)
        {
            string name = ReadString(data, ref cursor);
            var tag = (WireTag)Read<byte>(data, ref cursor);
            object value = ReadValue(data, ref cursor, tag);
            Assign(script, scriptType, name, tag, value);
        }
    }

    private static void Assign(EntityScript script, Type scriptType, string name, WireTag tag, object value)
    {
        FieldInfo? field = scriptType.GetField(name, BindingFlags.Public | BindingFlags.Instance);
        if (field is null || field.IsInitOnly || field.IsLiteral)
        {
            Log.Write(LogLevel.Warn, $"[CSharpBinding] {scriptType.FullName} has no assignable public field '{name}'.");
            return;
        }

        object converted = value;
        if (tag == WireTag.Enum)
        {
            if (!field.FieldType.IsEnum || !Enum.TryParse(field.FieldType, (string)value, false, out object? parsed) || parsed is null)
            {
                Log.Write(LogLevel.Warn, $"[CSharpBinding] '{value}' is not a member of {field.FieldType.FullName} (field '{name}').");
                return;
            }
            converted = parsed;
        }
        else if (value.GetType() != field.FieldType)
        {
            Log.Write(LogLevel.Warn, $"[CSharpBinding] Field '{name}' of {scriptType.FullName} is {field.FieldType.Name}, not {value.GetType().Name}.");
            return;
        }

        field.SetValue(script, converted);
    }

    private static object ReadValue(ReadOnlySpan<byte> data, ref int cursor, WireTag tag)
    {
        switch (tag)
        {
            case WireTag.Bool: return Read<byte>(data, ref cursor) != 0;
            case WireTag.Int: return Read<int>(data, ref cursor);
            case WireTag.Float: return Read<float>(data, ref cursor);
            case WireTag.Double: return Read<double>(data, ref cursor);
            case WireTag.String:
            case WireTag.Enum: return ReadString(data, ref cursor);
            case WireTag.Float2: return Read<float2>(data, ref cursor);
            case WireTag.Float3: return Read<float3>(data, ref cursor);
            case WireTag.Float4: return Read<float4>(data, ref cursor);
            case WireTag.Double3: return Read<double3>(data, ref cursor);
            default: throw new InvalidOperationException($"Unknown script field tag {(byte)tag}.");
        }
    }

    private static T Read<T>(ReadOnlySpan<byte> data, ref int cursor) where T : struct
    {
        T value = MemoryMarshal.Read<T>(data.Slice(cursor));
        cursor += Unsafe.SizeOf<T>();
        return value;
    }

    private static string ReadString(ReadOnlySpan<byte> data, ref int cursor)
    {
        int length = Read<int>(data, ref cursor);
        string text = Encoding.UTF8.GetString(data.Slice(cursor, length));
        cursor += length;
        return text;
    }
}
