using System.Runtime.InteropServices;

namespace HyperEngine;

[StructLayout(LayoutKind.Sequential)]
public readonly struct float2x2
{
    public readonly float2 c0, c1;
    public float2x2(float2 c0, float2 c1) => (this.c0, this.c1) = (c0, c1);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct float3x3
{
    public readonly float3 c0, c1, c2;
    public float3x3(float3 c0, float3 c1, float3 c2) => (this.c0, this.c1, this.c2) = (c0, c1, c2);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct float4x4
{
    public readonly float4 c0, c1, c2, c3;
    public float4x4(float4 c0, float4 c1, float4 c2, float4 c3) =>
        (this.c0, this.c1, this.c2, this.c3) = (c0, c1, c2, c3);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct double2x2
{
    public readonly double2 c0, c1;
    public double2x2(double2 c0, double2 c1) => (this.c0, this.c1) = (c0, c1);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct double3x3
{
    public readonly double3 c0, c1, c2;
    public double3x3(double3 c0, double3 c1, double3 c2) => (this.c0, this.c1, this.c2) = (c0, c1, c2);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct double4x4
{
    public readonly double4 c0, c1, c2, c3;
    public double4x4(double4 c0, double4 c1, double4 c2, double4 c3) =>
        (this.c0, this.c1, this.c2, this.c3) = (c0, c1, c2, c3);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct float3x4
{
    public readonly float4 c0, c1, c2;
    public float3x4(float4 c0, float4 c1, float4 c2) => (this.c0, this.c1, this.c2) = (c0, c1, c2);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct double3x4
{
    public readonly double4 c0, c1, c2;
    public double3x4(double4 c0, double4 c1, double4 c2) => (this.c0, this.c1, this.c2) = (c0, c1, c2);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct float4x3
{
    public readonly float3 c0, c1, c2, c3;
    public float4x3(float3 c0, float3 c1, float3 c2, float3 c3) =>
        (this.c0, this.c1, this.c2, this.c3) = (c0, c1, c2, c3);
}

[StructLayout(LayoutKind.Sequential)]
public readonly struct double4x3
{
    public readonly double3 c0, c1, c2, c3;
    public double4x3(double3 c0, double3 c1, double3 c2, double3 c3) =>
        (this.c0, this.c1, this.c2, this.c3) = (c0, c1, c2, c3);
}
