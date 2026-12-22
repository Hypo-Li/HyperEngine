#nullable enable

using System;
using System.Runtime.InteropServices;

namespace HyperEngine;

[StructLayout(LayoutKind.Sequential)]
public readonly struct Guid : IEquatable<Guid>
{
    internal readonly uint a, b, c, d;

    public bool IsValid => (a | b | c | d) != 0;

    public bool Equals(Guid other) => a == other.a && b == other.b && c == other.c && d == other.d;

    public override bool Equals(object? obj) => obj is Guid other && Equals(other);

    public override int GetHashCode() => HashCode.Combine(a, b, c, d);

    public static bool operator ==(Guid left, Guid right) => left.Equals(right);

    public static bool operator !=(Guid left, Guid right) => !left.Equals(right);
}
