using System.Runtime.InteropServices;

namespace HyperEngine;

[StructLayout(LayoutKind.Sequential)]
public readonly struct float2
{
    public readonly float x, y;

    public float2(float x, float y) => (this.x, this.y) = (x, y);

    public static float2 operator +(float2 left, float2 right) => new(left.x + right.x, left.y + right.y);
    public static float2 operator -(float2 left, float2 right) => new(left.x - right.x, left.y - right.y);
    public static float2 operator *(float2 value, float scalar) => new(value.x * scalar, value.y * scalar);
    public static float2 operator /(float2 value, float scalar) => new(value.x / scalar, value.y / scalar);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct float3
{
    public readonly float x, y, z;

    public float3(float x, float y, float z) => (this.x, this.y, this.z) = (x, y, z);

    public static float3 operator +(float3 left, float3 right) => new(left.x + right.x, left.y + right.y, left.z + right.z);
    public static float3 operator -(float3 left, float3 right) => new(left.x - right.x, left.y - right.y, left.z - right.z);
    public static float3 operator *(float3 value, float scalar) => new(value.x * scalar, value.y * scalar, value.z * scalar);
    public static float3 operator /(float3 value, float scalar) => new(value.x / scalar, value.y / scalar, value.z / scalar);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct float4
{
    public readonly float x, y, z, w;

    public float4(float x, float y, float z, float w) =>
        (this.x, this.y, this.z, this.w) = (x, y, z, w);

    public static float4 operator +(float4 left, float4 right) =>
        new(left.x + right.x, left.y + right.y, left.z + right.z, left.w + right.w);
    public static float4 operator -(float4 left, float4 right) =>
        new(left.x - right.x, left.y - right.y, left.z - right.z, left.w - right.w);
    public static float4 operator *(float4 value, float scalar) =>
        new(value.x * scalar, value.y * scalar, value.z * scalar, value.w * scalar);
    public static float4 operator /(float4 value, float scalar) =>
        new(value.x / scalar, value.y / scalar, value.z / scalar, value.w / scalar);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct double2
{
    public readonly double x, y;

    public double2(double x, double y) => (this.x, this.y) = (x, y);

    public static double2 operator +(double2 left, double2 right) => new(left.x + right.x, left.y + right.y);
    public static double2 operator -(double2 left, double2 right) => new(left.x - right.x, left.y - right.y);
    public static double2 operator *(double2 value, double scalar) => new(value.x * scalar, value.y * scalar);
    public static double2 operator /(double2 value, double scalar) => new(value.x / scalar, value.y / scalar);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct double3
{
    public readonly double x, y, z;

    public double3(double x, double y, double z) => (this.x, this.y, this.z) = (x, y, z);

    public static double3 operator +(double3 left, double3 right) => new(left.x + right.x, left.y + right.y, left.z + right.z);
    public static double3 operator -(double3 left, double3 right) => new(left.x - right.x, left.y - right.y, left.z - right.z);
    public static double3 operator *(double3 value, double scalar) => new(value.x * scalar, value.y * scalar, value.z * scalar);
    public static double3 operator /(double3 value, double scalar) => new(value.x / scalar, value.y / scalar, value.z / scalar);

    public override string ToString() => $"({x}, {y}, {z})";
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct double4
{
    public readonly double x, y, z, w;

    public double4(double x, double y, double z, double w) =>
        (this.x, this.y, this.z, this.w) = (x, y, z, w);

    public static double4 operator +(double4 left, double4 right) =>
        new(left.x + right.x, left.y + right.y, left.z + right.z, left.w + right.w);
    public static double4 operator -(double4 left, double4 right) =>
        new(left.x - right.x, left.y - right.y, left.z - right.z, left.w - right.w);
    public static double4 operator *(double4 value, double scalar) =>
        new(value.x * scalar, value.y * scalar, value.z * scalar, value.w * scalar);
    public static double4 operator /(double4 value, double scalar) =>
        new(value.x / scalar, value.y / scalar, value.z / scalar, value.w / scalar);
}
