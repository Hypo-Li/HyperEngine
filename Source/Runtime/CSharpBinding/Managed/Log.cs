using System.Runtime.CompilerServices;

namespace HyperEngine;

public enum LogLevel
{
    Debug,
    Info,
    Warn,
    Error,
}

public static unsafe class Log
{
    private static readonly delegate* unmanaged[Cdecl]<int, byte*, void> sWrite =
        (delegate* unmanaged[Cdecl]<int, byte*, void>)NativeBindings.Get("Log.Write");

    public static void Debug(string message, [CallerFilePath] string file = "", [CallerLineNumber] int line = 0) =>
        Write(LogLevel.Debug, $"[{file}:{line}] {message}");

    public static void Info(string message, [CallerFilePath] string file = "", [CallerLineNumber] int line = 0) =>
        Write(LogLevel.Info, $"[{file}:{line}] {message}");

    public static void Warn(string message, [CallerFilePath] string file = "", [CallerLineNumber] int line = 0) =>
        Write(LogLevel.Warn, $"[{file}:{line}] {message}");

    public static void Error(string message, [CallerFilePath] string file = "", [CallerLineNumber] int line = 0) =>
        Write(LogLevel.Error, $"[{file}:{line}] {message}");

    internal static void Write(LogLevel level, string message)
    {
        byte[] utf8Message = NativeBindings.ToUtf8(message);
        fixed (byte* messagePointer = utf8Message)
        {
            sWrite((int)level, messagePointer);
        }
    }
}
