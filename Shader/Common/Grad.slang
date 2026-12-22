#pragma once
// 由 Script/GenerateGrad.py 生成, 请勿手改
#include <Common/WorldCoordinate.slang>

#if RESOLVE_DERIVATIVE_ANALYSIS
GradFloat4 gradSampled(float4 value) { return GradFloat4.make(value, ddx(value), ddy(value)); }
GradFloat gradSampledScalar(float value) { return GradFloat.make(value, ddx(value), ddy(value)); }
#else
GradFloat4 gradSampled(float4 value) { return GradFloat4.make(value, float4(0.0), float4(0.0)); }
GradFloat gradSampledScalar(float value) { return GradFloat.make(value, 0.0, 0.0); }
#endif

struct GradFloat
{
    float value;
    float dx;
    float dy;

    __init() { value = float(0.0); dx = float(0.0); dy = float(0.0); }

    static GradFloat make(float value_, float dx_, float dy_)
    {
        GradFloat result;
        result.value = value_;
        result.dx = dx_;
        result.dy = dy_;
        return result;
    }

    __implicit_conversion __init(float x) { value = float(x); dx = float(0.0); dy = float(0.0); }
    __implicit_conversion __init(int x) { value = float(float(x)); dx = float(0.0); dy = float(0.0); }
    __implicit_conversion __init(uint x) { value = float(float(x)); dx = float(0.0); dy = float(0.0); }
    __init(bool x) { value = x ? 1.0 : 0.0; dx = 0.0; dy = 0.0; }
    __init(GradFloat2 s) { value = s.value.x; dx = s.dx.x; dy = s.dy.x; }
    __init(GradFloat3 s) { value = s.value.x; dx = s.dx.x; dy = s.dy.x; }
    __init(GradFloat4 s) { value = s.value.x; dx = s.dx.x; dy = s.dy.x; }
    property GradFloat x { get { return this; } set { this = newValue; } }
    property GradFloat2 xx { get { return GradFloat2.make(float2(value), float2(dx), float2(dy)); } }
    property GradFloat3 xxx { get { return GradFloat3.make(float3(value), float3(dx), float3(dy)); } }
    property GradFloat4 xxxx { get { return GradFloat4.make(float4(value), float4(dx), float4(dy)); } }
    property GradFloat r { get { return this; } set { this = newValue; } }
    property GradFloat2 rr { get { return GradFloat2.make(float2(value), float2(dx), float2(dy)); } }
    property GradFloat3 rrr { get { return GradFloat3.make(float3(value), float3(dx), float3(dy)); } }
    property GradFloat4 rrrr { get { return GradFloat4.make(float4(value), float4(dx), float4(dy)); } }
};

struct GradFloat2
{
    float2 value;
    float2 dx;
    float2 dy;

    __init() { value = float2(0.0); dx = float2(0.0); dy = float2(0.0); }

    static GradFloat2 make(float2 value_, float2 dx_, float2 dy_)
    {
        GradFloat2 result;
        result.value = value_;
        result.dx = dx_;
        result.dy = dy_;
        return result;
    }

    __implicit_conversion __init(float x) { value = float2(x); dx = float2(0.0); dy = float2(0.0); }
    __implicit_conversion __init(int x) { value = float2(float(x)); dx = float2(0.0); dy = float2(0.0); }
    __implicit_conversion __init(uint x) { value = float2(float(x)); dx = float2(0.0); dy = float2(0.0); }
    __implicit_conversion __init(float2 x) { value = x; dx = float2(0.0); dy = float2(0.0); }
    __implicit_conversion __init(GradFloat s) { value = float2(s.value); dx = float2(s.dx); dy = float2(s.dy); }
    __init(GradFloat3 s) { value = s.value.xy; dx = s.dx.xy; dy = s.dy.xy; }
    __init(GradFloat4 s) { value = s.value.xy; dx = s.dx.xy; dy = s.dy.xy; }
    __init(GradFloat a0, GradFloat a1) { value = float2(a0.value, a1.value); dx = float2(a0.dx, a1.dx); dy = float2(a0.dy, a1.dy); }
    property GradFloat x { get { return GradFloat.make(value.x, dx.x, dy.x); } set { value.x = newValue.value; dx.x = newValue.dx; dy.x = newValue.dy; } }
    property GradFloat y { get { return GradFloat.make(value.y, dx.y, dy.y); } set { value.y = newValue.value; dx.y = newValue.dx; dy.y = newValue.dy; } }
    property GradFloat2 xx { get { return GradFloat2.make(value.xx, dx.xx, dy.xx); } }
    property GradFloat2 xy { get { return GradFloat2.make(value.xy, dx.xy, dy.xy); } set { value.xy = newValue.value; dx.xy = newValue.dx; dy.xy = newValue.dy; } }
    property GradFloat2 yx { get { return GradFloat2.make(value.yx, dx.yx, dy.yx); } set { value.yx = newValue.value; dx.yx = newValue.dx; dy.yx = newValue.dy; } }
    property GradFloat2 yy { get { return GradFloat2.make(value.yy, dx.yy, dy.yy); } }
    property GradFloat3 xxx { get { return GradFloat3.make(value.xxx, dx.xxx, dy.xxx); } }
    property GradFloat3 xxy { get { return GradFloat3.make(value.xxy, dx.xxy, dy.xxy); } }
    property GradFloat3 xyx { get { return GradFloat3.make(value.xyx, dx.xyx, dy.xyx); } }
    property GradFloat3 xyy { get { return GradFloat3.make(value.xyy, dx.xyy, dy.xyy); } }
    property GradFloat3 yxx { get { return GradFloat3.make(value.yxx, dx.yxx, dy.yxx); } }
    property GradFloat3 yxy { get { return GradFloat3.make(value.yxy, dx.yxy, dy.yxy); } }
    property GradFloat3 yyx { get { return GradFloat3.make(value.yyx, dx.yyx, dy.yyx); } }
    property GradFloat3 yyy { get { return GradFloat3.make(value.yyy, dx.yyy, dy.yyy); } }
    property GradFloat4 xxxx { get { return GradFloat4.make(value.xxxx, dx.xxxx, dy.xxxx); } }
    property GradFloat4 xxxy { get { return GradFloat4.make(value.xxxy, dx.xxxy, dy.xxxy); } }
    property GradFloat4 xxyx { get { return GradFloat4.make(value.xxyx, dx.xxyx, dy.xxyx); } }
    property GradFloat4 xxyy { get { return GradFloat4.make(value.xxyy, dx.xxyy, dy.xxyy); } }
    property GradFloat4 xyxx { get { return GradFloat4.make(value.xyxx, dx.xyxx, dy.xyxx); } }
    property GradFloat4 xyxy { get { return GradFloat4.make(value.xyxy, dx.xyxy, dy.xyxy); } }
    property GradFloat4 xyyx { get { return GradFloat4.make(value.xyyx, dx.xyyx, dy.xyyx); } }
    property GradFloat4 xyyy { get { return GradFloat4.make(value.xyyy, dx.xyyy, dy.xyyy); } }
    property GradFloat4 yxxx { get { return GradFloat4.make(value.yxxx, dx.yxxx, dy.yxxx); } }
    property GradFloat4 yxxy { get { return GradFloat4.make(value.yxxy, dx.yxxy, dy.yxxy); } }
    property GradFloat4 yxyx { get { return GradFloat4.make(value.yxyx, dx.yxyx, dy.yxyx); } }
    property GradFloat4 yxyy { get { return GradFloat4.make(value.yxyy, dx.yxyy, dy.yxyy); } }
    property GradFloat4 yyxx { get { return GradFloat4.make(value.yyxx, dx.yyxx, dy.yyxx); } }
    property GradFloat4 yyxy { get { return GradFloat4.make(value.yyxy, dx.yyxy, dy.yyxy); } }
    property GradFloat4 yyyx { get { return GradFloat4.make(value.yyyx, dx.yyyx, dy.yyyx); } }
    property GradFloat4 yyyy { get { return GradFloat4.make(value.yyyy, dx.yyyy, dy.yyyy); } }
    property GradFloat r { get { return GradFloat.make(value.r, dx.r, dy.r); } set { value.r = newValue.value; dx.r = newValue.dx; dy.r = newValue.dy; } }
    property GradFloat g { get { return GradFloat.make(value.g, dx.g, dy.g); } set { value.g = newValue.value; dx.g = newValue.dx; dy.g = newValue.dy; } }
    property GradFloat2 rr { get { return GradFloat2.make(value.rr, dx.rr, dy.rr); } }
    property GradFloat2 rg { get { return GradFloat2.make(value.rg, dx.rg, dy.rg); } set { value.rg = newValue.value; dx.rg = newValue.dx; dy.rg = newValue.dy; } }
    property GradFloat2 gr { get { return GradFloat2.make(value.gr, dx.gr, dy.gr); } set { value.gr = newValue.value; dx.gr = newValue.dx; dy.gr = newValue.dy; } }
    property GradFloat2 gg { get { return GradFloat2.make(value.gg, dx.gg, dy.gg); } }
    property GradFloat3 rrr { get { return GradFloat3.make(value.rrr, dx.rrr, dy.rrr); } }
    property GradFloat3 rrg { get { return GradFloat3.make(value.rrg, dx.rrg, dy.rrg); } }
    property GradFloat3 rgr { get { return GradFloat3.make(value.rgr, dx.rgr, dy.rgr); } }
    property GradFloat3 rgg { get { return GradFloat3.make(value.rgg, dx.rgg, dy.rgg); } }
    property GradFloat3 grr { get { return GradFloat3.make(value.grr, dx.grr, dy.grr); } }
    property GradFloat3 grg { get { return GradFloat3.make(value.grg, dx.grg, dy.grg); } }
    property GradFloat3 ggr { get { return GradFloat3.make(value.ggr, dx.ggr, dy.ggr); } }
    property GradFloat3 ggg { get { return GradFloat3.make(value.ggg, dx.ggg, dy.ggg); } }
    property GradFloat4 rrrr { get { return GradFloat4.make(value.rrrr, dx.rrrr, dy.rrrr); } }
    property GradFloat4 rrrg { get { return GradFloat4.make(value.rrrg, dx.rrrg, dy.rrrg); } }
    property GradFloat4 rrgr { get { return GradFloat4.make(value.rrgr, dx.rrgr, dy.rrgr); } }
    property GradFloat4 rrgg { get { return GradFloat4.make(value.rrgg, dx.rrgg, dy.rrgg); } }
    property GradFloat4 rgrr { get { return GradFloat4.make(value.rgrr, dx.rgrr, dy.rgrr); } }
    property GradFloat4 rgrg { get { return GradFloat4.make(value.rgrg, dx.rgrg, dy.rgrg); } }
    property GradFloat4 rggr { get { return GradFloat4.make(value.rggr, dx.rggr, dy.rggr); } }
    property GradFloat4 rggg { get { return GradFloat4.make(value.rggg, dx.rggg, dy.rggg); } }
    property GradFloat4 grrr { get { return GradFloat4.make(value.grrr, dx.grrr, dy.grrr); } }
    property GradFloat4 grrg { get { return GradFloat4.make(value.grrg, dx.grrg, dy.grrg); } }
    property GradFloat4 grgr { get { return GradFloat4.make(value.grgr, dx.grgr, dy.grgr); } }
    property GradFloat4 grgg { get { return GradFloat4.make(value.grgg, dx.grgg, dy.grgg); } }
    property GradFloat4 ggrr { get { return GradFloat4.make(value.ggrr, dx.ggrr, dy.ggrr); } }
    property GradFloat4 ggrg { get { return GradFloat4.make(value.ggrg, dx.ggrg, dy.ggrg); } }
    property GradFloat4 gggr { get { return GradFloat4.make(value.gggr, dx.gggr, dy.gggr); } }
    property GradFloat4 gggg { get { return GradFloat4.make(value.gggg, dx.gggg, dy.gggg); } }
};

struct GradFloat3
{
    float3 value;
    float3 dx;
    float3 dy;

    __init() { value = float3(0.0); dx = float3(0.0); dy = float3(0.0); }

    static GradFloat3 make(float3 value_, float3 dx_, float3 dy_)
    {
        GradFloat3 result;
        result.value = value_;
        result.dx = dx_;
        result.dy = dy_;
        return result;
    }

    __implicit_conversion __init(float x) { value = float3(x); dx = float3(0.0); dy = float3(0.0); }
    __implicit_conversion __init(int x) { value = float3(float(x)); dx = float3(0.0); dy = float3(0.0); }
    __implicit_conversion __init(uint x) { value = float3(float(x)); dx = float3(0.0); dy = float3(0.0); }
    __implicit_conversion __init(float3 x) { value = x; dx = float3(0.0); dy = float3(0.0); }
    __implicit_conversion __init(GradFloat s) { value = float3(s.value); dx = float3(s.dx); dy = float3(s.dy); }
    __init(GradFloat4 s) { value = s.value.xyz; dx = s.dx.xyz; dy = s.dy.xyz; }
    __init(GradFloat a0, GradFloat a1, GradFloat a2) { value = float3(a0.value, a1.value, a2.value); dx = float3(a0.dx, a1.dx, a2.dx); dy = float3(a0.dy, a1.dy, a2.dy); }
    __init(GradFloat a0, GradFloat2 a1) { value = float3(a0.value, a1.value); dx = float3(a0.dx, a1.dx); dy = float3(a0.dy, a1.dy); }
    __init(GradFloat2 a0, GradFloat a1) { value = float3(a0.value, a1.value); dx = float3(a0.dx, a1.dx); dy = float3(a0.dy, a1.dy); }
    property GradFloat x { get { return GradFloat.make(value.x, dx.x, dy.x); } set { value.x = newValue.value; dx.x = newValue.dx; dy.x = newValue.dy; } }
    property GradFloat y { get { return GradFloat.make(value.y, dx.y, dy.y); } set { value.y = newValue.value; dx.y = newValue.dx; dy.y = newValue.dy; } }
    property GradFloat z { get { return GradFloat.make(value.z, dx.z, dy.z); } set { value.z = newValue.value; dx.z = newValue.dx; dy.z = newValue.dy; } }
    property GradFloat2 xx { get { return GradFloat2.make(value.xx, dx.xx, dy.xx); } }
    property GradFloat2 xy { get { return GradFloat2.make(value.xy, dx.xy, dy.xy); } set { value.xy = newValue.value; dx.xy = newValue.dx; dy.xy = newValue.dy; } }
    property GradFloat2 xz { get { return GradFloat2.make(value.xz, dx.xz, dy.xz); } set { value.xz = newValue.value; dx.xz = newValue.dx; dy.xz = newValue.dy; } }
    property GradFloat2 yx { get { return GradFloat2.make(value.yx, dx.yx, dy.yx); } set { value.yx = newValue.value; dx.yx = newValue.dx; dy.yx = newValue.dy; } }
    property GradFloat2 yy { get { return GradFloat2.make(value.yy, dx.yy, dy.yy); } }
    property GradFloat2 yz { get { return GradFloat2.make(value.yz, dx.yz, dy.yz); } set { value.yz = newValue.value; dx.yz = newValue.dx; dy.yz = newValue.dy; } }
    property GradFloat2 zx { get { return GradFloat2.make(value.zx, dx.zx, dy.zx); } set { value.zx = newValue.value; dx.zx = newValue.dx; dy.zx = newValue.dy; } }
    property GradFloat2 zy { get { return GradFloat2.make(value.zy, dx.zy, dy.zy); } set { value.zy = newValue.value; dx.zy = newValue.dx; dy.zy = newValue.dy; } }
    property GradFloat2 zz { get { return GradFloat2.make(value.zz, dx.zz, dy.zz); } }
    property GradFloat3 xxx { get { return GradFloat3.make(value.xxx, dx.xxx, dy.xxx); } }
    property GradFloat3 xxy { get { return GradFloat3.make(value.xxy, dx.xxy, dy.xxy); } }
    property GradFloat3 xxz { get { return GradFloat3.make(value.xxz, dx.xxz, dy.xxz); } }
    property GradFloat3 xyx { get { return GradFloat3.make(value.xyx, dx.xyx, dy.xyx); } }
    property GradFloat3 xyy { get { return GradFloat3.make(value.xyy, dx.xyy, dy.xyy); } }
    property GradFloat3 xyz { get { return GradFloat3.make(value.xyz, dx.xyz, dy.xyz); } set { value.xyz = newValue.value; dx.xyz = newValue.dx; dy.xyz = newValue.dy; } }
    property GradFloat3 xzx { get { return GradFloat3.make(value.xzx, dx.xzx, dy.xzx); } }
    property GradFloat3 xzy { get { return GradFloat3.make(value.xzy, dx.xzy, dy.xzy); } set { value.xzy = newValue.value; dx.xzy = newValue.dx; dy.xzy = newValue.dy; } }
    property GradFloat3 xzz { get { return GradFloat3.make(value.xzz, dx.xzz, dy.xzz); } }
    property GradFloat3 yxx { get { return GradFloat3.make(value.yxx, dx.yxx, dy.yxx); } }
    property GradFloat3 yxy { get { return GradFloat3.make(value.yxy, dx.yxy, dy.yxy); } }
    property GradFloat3 yxz { get { return GradFloat3.make(value.yxz, dx.yxz, dy.yxz); } set { value.yxz = newValue.value; dx.yxz = newValue.dx; dy.yxz = newValue.dy; } }
    property GradFloat3 yyx { get { return GradFloat3.make(value.yyx, dx.yyx, dy.yyx); } }
    property GradFloat3 yyy { get { return GradFloat3.make(value.yyy, dx.yyy, dy.yyy); } }
    property GradFloat3 yyz { get { return GradFloat3.make(value.yyz, dx.yyz, dy.yyz); } }
    property GradFloat3 yzx { get { return GradFloat3.make(value.yzx, dx.yzx, dy.yzx); } set { value.yzx = newValue.value; dx.yzx = newValue.dx; dy.yzx = newValue.dy; } }
    property GradFloat3 yzy { get { return GradFloat3.make(value.yzy, dx.yzy, dy.yzy); } }
    property GradFloat3 yzz { get { return GradFloat3.make(value.yzz, dx.yzz, dy.yzz); } }
    property GradFloat3 zxx { get { return GradFloat3.make(value.zxx, dx.zxx, dy.zxx); } }
    property GradFloat3 zxy { get { return GradFloat3.make(value.zxy, dx.zxy, dy.zxy); } set { value.zxy = newValue.value; dx.zxy = newValue.dx; dy.zxy = newValue.dy; } }
    property GradFloat3 zxz { get { return GradFloat3.make(value.zxz, dx.zxz, dy.zxz); } }
    property GradFloat3 zyx { get { return GradFloat3.make(value.zyx, dx.zyx, dy.zyx); } set { value.zyx = newValue.value; dx.zyx = newValue.dx; dy.zyx = newValue.dy; } }
    property GradFloat3 zyy { get { return GradFloat3.make(value.zyy, dx.zyy, dy.zyy); } }
    property GradFloat3 zyz { get { return GradFloat3.make(value.zyz, dx.zyz, dy.zyz); } }
    property GradFloat3 zzx { get { return GradFloat3.make(value.zzx, dx.zzx, dy.zzx); } }
    property GradFloat3 zzy { get { return GradFloat3.make(value.zzy, dx.zzy, dy.zzy); } }
    property GradFloat3 zzz { get { return GradFloat3.make(value.zzz, dx.zzz, dy.zzz); } }
    property GradFloat4 xxxx { get { return GradFloat4.make(value.xxxx, dx.xxxx, dy.xxxx); } }
    property GradFloat4 xxxy { get { return GradFloat4.make(value.xxxy, dx.xxxy, dy.xxxy); } }
    property GradFloat4 xxxz { get { return GradFloat4.make(value.xxxz, dx.xxxz, dy.xxxz); } }
    property GradFloat4 xxyx { get { return GradFloat4.make(value.xxyx, dx.xxyx, dy.xxyx); } }
    property GradFloat4 xxyy { get { return GradFloat4.make(value.xxyy, dx.xxyy, dy.xxyy); } }
    property GradFloat4 xxyz { get { return GradFloat4.make(value.xxyz, dx.xxyz, dy.xxyz); } }
    property GradFloat4 xxzx { get { return GradFloat4.make(value.xxzx, dx.xxzx, dy.xxzx); } }
    property GradFloat4 xxzy { get { return GradFloat4.make(value.xxzy, dx.xxzy, dy.xxzy); } }
    property GradFloat4 xxzz { get { return GradFloat4.make(value.xxzz, dx.xxzz, dy.xxzz); } }
    property GradFloat4 xyxx { get { return GradFloat4.make(value.xyxx, dx.xyxx, dy.xyxx); } }
    property GradFloat4 xyxy { get { return GradFloat4.make(value.xyxy, dx.xyxy, dy.xyxy); } }
    property GradFloat4 xyxz { get { return GradFloat4.make(value.xyxz, dx.xyxz, dy.xyxz); } }
    property GradFloat4 xyyx { get { return GradFloat4.make(value.xyyx, dx.xyyx, dy.xyyx); } }
    property GradFloat4 xyyy { get { return GradFloat4.make(value.xyyy, dx.xyyy, dy.xyyy); } }
    property GradFloat4 xyyz { get { return GradFloat4.make(value.xyyz, dx.xyyz, dy.xyyz); } }
    property GradFloat4 xyzx { get { return GradFloat4.make(value.xyzx, dx.xyzx, dy.xyzx); } }
    property GradFloat4 xyzy { get { return GradFloat4.make(value.xyzy, dx.xyzy, dy.xyzy); } }
    property GradFloat4 xyzz { get { return GradFloat4.make(value.xyzz, dx.xyzz, dy.xyzz); } }
    property GradFloat4 xzxx { get { return GradFloat4.make(value.xzxx, dx.xzxx, dy.xzxx); } }
    property GradFloat4 xzxy { get { return GradFloat4.make(value.xzxy, dx.xzxy, dy.xzxy); } }
    property GradFloat4 xzxz { get { return GradFloat4.make(value.xzxz, dx.xzxz, dy.xzxz); } }
    property GradFloat4 xzyx { get { return GradFloat4.make(value.xzyx, dx.xzyx, dy.xzyx); } }
    property GradFloat4 xzyy { get { return GradFloat4.make(value.xzyy, dx.xzyy, dy.xzyy); } }
    property GradFloat4 xzyz { get { return GradFloat4.make(value.xzyz, dx.xzyz, dy.xzyz); } }
    property GradFloat4 xzzx { get { return GradFloat4.make(value.xzzx, dx.xzzx, dy.xzzx); } }
    property GradFloat4 xzzy { get { return GradFloat4.make(value.xzzy, dx.xzzy, dy.xzzy); } }
    property GradFloat4 xzzz { get { return GradFloat4.make(value.xzzz, dx.xzzz, dy.xzzz); } }
    property GradFloat4 yxxx { get { return GradFloat4.make(value.yxxx, dx.yxxx, dy.yxxx); } }
    property GradFloat4 yxxy { get { return GradFloat4.make(value.yxxy, dx.yxxy, dy.yxxy); } }
    property GradFloat4 yxxz { get { return GradFloat4.make(value.yxxz, dx.yxxz, dy.yxxz); } }
    property GradFloat4 yxyx { get { return GradFloat4.make(value.yxyx, dx.yxyx, dy.yxyx); } }
    property GradFloat4 yxyy { get { return GradFloat4.make(value.yxyy, dx.yxyy, dy.yxyy); } }
    property GradFloat4 yxyz { get { return GradFloat4.make(value.yxyz, dx.yxyz, dy.yxyz); } }
    property GradFloat4 yxzx { get { return GradFloat4.make(value.yxzx, dx.yxzx, dy.yxzx); } }
    property GradFloat4 yxzy { get { return GradFloat4.make(value.yxzy, dx.yxzy, dy.yxzy); } }
    property GradFloat4 yxzz { get { return GradFloat4.make(value.yxzz, dx.yxzz, dy.yxzz); } }
    property GradFloat4 yyxx { get { return GradFloat4.make(value.yyxx, dx.yyxx, dy.yyxx); } }
    property GradFloat4 yyxy { get { return GradFloat4.make(value.yyxy, dx.yyxy, dy.yyxy); } }
    property GradFloat4 yyxz { get { return GradFloat4.make(value.yyxz, dx.yyxz, dy.yyxz); } }
    property GradFloat4 yyyx { get { return GradFloat4.make(value.yyyx, dx.yyyx, dy.yyyx); } }
    property GradFloat4 yyyy { get { return GradFloat4.make(value.yyyy, dx.yyyy, dy.yyyy); } }
    property GradFloat4 yyyz { get { return GradFloat4.make(value.yyyz, dx.yyyz, dy.yyyz); } }
    property GradFloat4 yyzx { get { return GradFloat4.make(value.yyzx, dx.yyzx, dy.yyzx); } }
    property GradFloat4 yyzy { get { return GradFloat4.make(value.yyzy, dx.yyzy, dy.yyzy); } }
    property GradFloat4 yyzz { get { return GradFloat4.make(value.yyzz, dx.yyzz, dy.yyzz); } }
    property GradFloat4 yzxx { get { return GradFloat4.make(value.yzxx, dx.yzxx, dy.yzxx); } }
    property GradFloat4 yzxy { get { return GradFloat4.make(value.yzxy, dx.yzxy, dy.yzxy); } }
    property GradFloat4 yzxz { get { return GradFloat4.make(value.yzxz, dx.yzxz, dy.yzxz); } }
    property GradFloat4 yzyx { get { return GradFloat4.make(value.yzyx, dx.yzyx, dy.yzyx); } }
    property GradFloat4 yzyy { get { return GradFloat4.make(value.yzyy, dx.yzyy, dy.yzyy); } }
    property GradFloat4 yzyz { get { return GradFloat4.make(value.yzyz, dx.yzyz, dy.yzyz); } }
    property GradFloat4 yzzx { get { return GradFloat4.make(value.yzzx, dx.yzzx, dy.yzzx); } }
    property GradFloat4 yzzy { get { return GradFloat4.make(value.yzzy, dx.yzzy, dy.yzzy); } }
    property GradFloat4 yzzz { get { return GradFloat4.make(value.yzzz, dx.yzzz, dy.yzzz); } }
    property GradFloat4 zxxx { get { return GradFloat4.make(value.zxxx, dx.zxxx, dy.zxxx); } }
    property GradFloat4 zxxy { get { return GradFloat4.make(value.zxxy, dx.zxxy, dy.zxxy); } }
    property GradFloat4 zxxz { get { return GradFloat4.make(value.zxxz, dx.zxxz, dy.zxxz); } }
    property GradFloat4 zxyx { get { return GradFloat4.make(value.zxyx, dx.zxyx, dy.zxyx); } }
    property GradFloat4 zxyy { get { return GradFloat4.make(value.zxyy, dx.zxyy, dy.zxyy); } }
    property GradFloat4 zxyz { get { return GradFloat4.make(value.zxyz, dx.zxyz, dy.zxyz); } }
    property GradFloat4 zxzx { get { return GradFloat4.make(value.zxzx, dx.zxzx, dy.zxzx); } }
    property GradFloat4 zxzy { get { return GradFloat4.make(value.zxzy, dx.zxzy, dy.zxzy); } }
    property GradFloat4 zxzz { get { return GradFloat4.make(value.zxzz, dx.zxzz, dy.zxzz); } }
    property GradFloat4 zyxx { get { return GradFloat4.make(value.zyxx, dx.zyxx, dy.zyxx); } }
    property GradFloat4 zyxy { get { return GradFloat4.make(value.zyxy, dx.zyxy, dy.zyxy); } }
    property GradFloat4 zyxz { get { return GradFloat4.make(value.zyxz, dx.zyxz, dy.zyxz); } }
    property GradFloat4 zyyx { get { return GradFloat4.make(value.zyyx, dx.zyyx, dy.zyyx); } }
    property GradFloat4 zyyy { get { return GradFloat4.make(value.zyyy, dx.zyyy, dy.zyyy); } }
    property GradFloat4 zyyz { get { return GradFloat4.make(value.zyyz, dx.zyyz, dy.zyyz); } }
    property GradFloat4 zyzx { get { return GradFloat4.make(value.zyzx, dx.zyzx, dy.zyzx); } }
    property GradFloat4 zyzy { get { return GradFloat4.make(value.zyzy, dx.zyzy, dy.zyzy); } }
    property GradFloat4 zyzz { get { return GradFloat4.make(value.zyzz, dx.zyzz, dy.zyzz); } }
    property GradFloat4 zzxx { get { return GradFloat4.make(value.zzxx, dx.zzxx, dy.zzxx); } }
    property GradFloat4 zzxy { get { return GradFloat4.make(value.zzxy, dx.zzxy, dy.zzxy); } }
    property GradFloat4 zzxz { get { return GradFloat4.make(value.zzxz, dx.zzxz, dy.zzxz); } }
    property GradFloat4 zzyx { get { return GradFloat4.make(value.zzyx, dx.zzyx, dy.zzyx); } }
    property GradFloat4 zzyy { get { return GradFloat4.make(value.zzyy, dx.zzyy, dy.zzyy); } }
    property GradFloat4 zzyz { get { return GradFloat4.make(value.zzyz, dx.zzyz, dy.zzyz); } }
    property GradFloat4 zzzx { get { return GradFloat4.make(value.zzzx, dx.zzzx, dy.zzzx); } }
    property GradFloat4 zzzy { get { return GradFloat4.make(value.zzzy, dx.zzzy, dy.zzzy); } }
    property GradFloat4 zzzz { get { return GradFloat4.make(value.zzzz, dx.zzzz, dy.zzzz); } }
    property GradFloat r { get { return GradFloat.make(value.r, dx.r, dy.r); } set { value.r = newValue.value; dx.r = newValue.dx; dy.r = newValue.dy; } }
    property GradFloat g { get { return GradFloat.make(value.g, dx.g, dy.g); } set { value.g = newValue.value; dx.g = newValue.dx; dy.g = newValue.dy; } }
    property GradFloat b { get { return GradFloat.make(value.b, dx.b, dy.b); } set { value.b = newValue.value; dx.b = newValue.dx; dy.b = newValue.dy; } }
    property GradFloat2 rr { get { return GradFloat2.make(value.rr, dx.rr, dy.rr); } }
    property GradFloat2 rg { get { return GradFloat2.make(value.rg, dx.rg, dy.rg); } set { value.rg = newValue.value; dx.rg = newValue.dx; dy.rg = newValue.dy; } }
    property GradFloat2 rb { get { return GradFloat2.make(value.rb, dx.rb, dy.rb); } set { value.rb = newValue.value; dx.rb = newValue.dx; dy.rb = newValue.dy; } }
    property GradFloat2 gr { get { return GradFloat2.make(value.gr, dx.gr, dy.gr); } set { value.gr = newValue.value; dx.gr = newValue.dx; dy.gr = newValue.dy; } }
    property GradFloat2 gg { get { return GradFloat2.make(value.gg, dx.gg, dy.gg); } }
    property GradFloat2 gb { get { return GradFloat2.make(value.gb, dx.gb, dy.gb); } set { value.gb = newValue.value; dx.gb = newValue.dx; dy.gb = newValue.dy; } }
    property GradFloat2 br { get { return GradFloat2.make(value.br, dx.br, dy.br); } set { value.br = newValue.value; dx.br = newValue.dx; dy.br = newValue.dy; } }
    property GradFloat2 bg { get { return GradFloat2.make(value.bg, dx.bg, dy.bg); } set { value.bg = newValue.value; dx.bg = newValue.dx; dy.bg = newValue.dy; } }
    property GradFloat2 bb { get { return GradFloat2.make(value.bb, dx.bb, dy.bb); } }
    property GradFloat3 rrr { get { return GradFloat3.make(value.rrr, dx.rrr, dy.rrr); } }
    property GradFloat3 rrg { get { return GradFloat3.make(value.rrg, dx.rrg, dy.rrg); } }
    property GradFloat3 rrb { get { return GradFloat3.make(value.rrb, dx.rrb, dy.rrb); } }
    property GradFloat3 rgr { get { return GradFloat3.make(value.rgr, dx.rgr, dy.rgr); } }
    property GradFloat3 rgg { get { return GradFloat3.make(value.rgg, dx.rgg, dy.rgg); } }
    property GradFloat3 rgb { get { return GradFloat3.make(value.rgb, dx.rgb, dy.rgb); } set { value.rgb = newValue.value; dx.rgb = newValue.dx; dy.rgb = newValue.dy; } }
    property GradFloat3 rbr { get { return GradFloat3.make(value.rbr, dx.rbr, dy.rbr); } }
    property GradFloat3 rbg { get { return GradFloat3.make(value.rbg, dx.rbg, dy.rbg); } set { value.rbg = newValue.value; dx.rbg = newValue.dx; dy.rbg = newValue.dy; } }
    property GradFloat3 rbb { get { return GradFloat3.make(value.rbb, dx.rbb, dy.rbb); } }
    property GradFloat3 grr { get { return GradFloat3.make(value.grr, dx.grr, dy.grr); } }
    property GradFloat3 grg { get { return GradFloat3.make(value.grg, dx.grg, dy.grg); } }
    property GradFloat3 grb { get { return GradFloat3.make(value.grb, dx.grb, dy.grb); } set { value.grb = newValue.value; dx.grb = newValue.dx; dy.grb = newValue.dy; } }
    property GradFloat3 ggr { get { return GradFloat3.make(value.ggr, dx.ggr, dy.ggr); } }
    property GradFloat3 ggg { get { return GradFloat3.make(value.ggg, dx.ggg, dy.ggg); } }
    property GradFloat3 ggb { get { return GradFloat3.make(value.ggb, dx.ggb, dy.ggb); } }
    property GradFloat3 gbr { get { return GradFloat3.make(value.gbr, dx.gbr, dy.gbr); } set { value.gbr = newValue.value; dx.gbr = newValue.dx; dy.gbr = newValue.dy; } }
    property GradFloat3 gbg { get { return GradFloat3.make(value.gbg, dx.gbg, dy.gbg); } }
    property GradFloat3 gbb { get { return GradFloat3.make(value.gbb, dx.gbb, dy.gbb); } }
    property GradFloat3 brr { get { return GradFloat3.make(value.brr, dx.brr, dy.brr); } }
    property GradFloat3 brg { get { return GradFloat3.make(value.brg, dx.brg, dy.brg); } set { value.brg = newValue.value; dx.brg = newValue.dx; dy.brg = newValue.dy; } }
    property GradFloat3 brb { get { return GradFloat3.make(value.brb, dx.brb, dy.brb); } }
    property GradFloat3 bgr { get { return GradFloat3.make(value.bgr, dx.bgr, dy.bgr); } set { value.bgr = newValue.value; dx.bgr = newValue.dx; dy.bgr = newValue.dy; } }
    property GradFloat3 bgg { get { return GradFloat3.make(value.bgg, dx.bgg, dy.bgg); } }
    property GradFloat3 bgb { get { return GradFloat3.make(value.bgb, dx.bgb, dy.bgb); } }
    property GradFloat3 bbr { get { return GradFloat3.make(value.bbr, dx.bbr, dy.bbr); } }
    property GradFloat3 bbg { get { return GradFloat3.make(value.bbg, dx.bbg, dy.bbg); } }
    property GradFloat3 bbb { get { return GradFloat3.make(value.bbb, dx.bbb, dy.bbb); } }
    property GradFloat4 rrrr { get { return GradFloat4.make(value.rrrr, dx.rrrr, dy.rrrr); } }
    property GradFloat4 rrrg { get { return GradFloat4.make(value.rrrg, dx.rrrg, dy.rrrg); } }
    property GradFloat4 rrrb { get { return GradFloat4.make(value.rrrb, dx.rrrb, dy.rrrb); } }
    property GradFloat4 rrgr { get { return GradFloat4.make(value.rrgr, dx.rrgr, dy.rrgr); } }
    property GradFloat4 rrgg { get { return GradFloat4.make(value.rrgg, dx.rrgg, dy.rrgg); } }
    property GradFloat4 rrgb { get { return GradFloat4.make(value.rrgb, dx.rrgb, dy.rrgb); } }
    property GradFloat4 rrbr { get { return GradFloat4.make(value.rrbr, dx.rrbr, dy.rrbr); } }
    property GradFloat4 rrbg { get { return GradFloat4.make(value.rrbg, dx.rrbg, dy.rrbg); } }
    property GradFloat4 rrbb { get { return GradFloat4.make(value.rrbb, dx.rrbb, dy.rrbb); } }
    property GradFloat4 rgrr { get { return GradFloat4.make(value.rgrr, dx.rgrr, dy.rgrr); } }
    property GradFloat4 rgrg { get { return GradFloat4.make(value.rgrg, dx.rgrg, dy.rgrg); } }
    property GradFloat4 rgrb { get { return GradFloat4.make(value.rgrb, dx.rgrb, dy.rgrb); } }
    property GradFloat4 rggr { get { return GradFloat4.make(value.rggr, dx.rggr, dy.rggr); } }
    property GradFloat4 rggg { get { return GradFloat4.make(value.rggg, dx.rggg, dy.rggg); } }
    property GradFloat4 rggb { get { return GradFloat4.make(value.rggb, dx.rggb, dy.rggb); } }
    property GradFloat4 rgbr { get { return GradFloat4.make(value.rgbr, dx.rgbr, dy.rgbr); } }
    property GradFloat4 rgbg { get { return GradFloat4.make(value.rgbg, dx.rgbg, dy.rgbg); } }
    property GradFloat4 rgbb { get { return GradFloat4.make(value.rgbb, dx.rgbb, dy.rgbb); } }
    property GradFloat4 rbrr { get { return GradFloat4.make(value.rbrr, dx.rbrr, dy.rbrr); } }
    property GradFloat4 rbrg { get { return GradFloat4.make(value.rbrg, dx.rbrg, dy.rbrg); } }
    property GradFloat4 rbrb { get { return GradFloat4.make(value.rbrb, dx.rbrb, dy.rbrb); } }
    property GradFloat4 rbgr { get { return GradFloat4.make(value.rbgr, dx.rbgr, dy.rbgr); } }
    property GradFloat4 rbgg { get { return GradFloat4.make(value.rbgg, dx.rbgg, dy.rbgg); } }
    property GradFloat4 rbgb { get { return GradFloat4.make(value.rbgb, dx.rbgb, dy.rbgb); } }
    property GradFloat4 rbbr { get { return GradFloat4.make(value.rbbr, dx.rbbr, dy.rbbr); } }
    property GradFloat4 rbbg { get { return GradFloat4.make(value.rbbg, dx.rbbg, dy.rbbg); } }
    property GradFloat4 rbbb { get { return GradFloat4.make(value.rbbb, dx.rbbb, dy.rbbb); } }
    property GradFloat4 grrr { get { return GradFloat4.make(value.grrr, dx.grrr, dy.grrr); } }
    property GradFloat4 grrg { get { return GradFloat4.make(value.grrg, dx.grrg, dy.grrg); } }
    property GradFloat4 grrb { get { return GradFloat4.make(value.grrb, dx.grrb, dy.grrb); } }
    property GradFloat4 grgr { get { return GradFloat4.make(value.grgr, dx.grgr, dy.grgr); } }
    property GradFloat4 grgg { get { return GradFloat4.make(value.grgg, dx.grgg, dy.grgg); } }
    property GradFloat4 grgb { get { return GradFloat4.make(value.grgb, dx.grgb, dy.grgb); } }
    property GradFloat4 grbr { get { return GradFloat4.make(value.grbr, dx.grbr, dy.grbr); } }
    property GradFloat4 grbg { get { return GradFloat4.make(value.grbg, dx.grbg, dy.grbg); } }
    property GradFloat4 grbb { get { return GradFloat4.make(value.grbb, dx.grbb, dy.grbb); } }
    property GradFloat4 ggrr { get { return GradFloat4.make(value.ggrr, dx.ggrr, dy.ggrr); } }
    property GradFloat4 ggrg { get { return GradFloat4.make(value.ggrg, dx.ggrg, dy.ggrg); } }
    property GradFloat4 ggrb { get { return GradFloat4.make(value.ggrb, dx.ggrb, dy.ggrb); } }
    property GradFloat4 gggr { get { return GradFloat4.make(value.gggr, dx.gggr, dy.gggr); } }
    property GradFloat4 gggg { get { return GradFloat4.make(value.gggg, dx.gggg, dy.gggg); } }
    property GradFloat4 gggb { get { return GradFloat4.make(value.gggb, dx.gggb, dy.gggb); } }
    property GradFloat4 ggbr { get { return GradFloat4.make(value.ggbr, dx.ggbr, dy.ggbr); } }
    property GradFloat4 ggbg { get { return GradFloat4.make(value.ggbg, dx.ggbg, dy.ggbg); } }
    property GradFloat4 ggbb { get { return GradFloat4.make(value.ggbb, dx.ggbb, dy.ggbb); } }
    property GradFloat4 gbrr { get { return GradFloat4.make(value.gbrr, dx.gbrr, dy.gbrr); } }
    property GradFloat4 gbrg { get { return GradFloat4.make(value.gbrg, dx.gbrg, dy.gbrg); } }
    property GradFloat4 gbrb { get { return GradFloat4.make(value.gbrb, dx.gbrb, dy.gbrb); } }
    property GradFloat4 gbgr { get { return GradFloat4.make(value.gbgr, dx.gbgr, dy.gbgr); } }
    property GradFloat4 gbgg { get { return GradFloat4.make(value.gbgg, dx.gbgg, dy.gbgg); } }
    property GradFloat4 gbgb { get { return GradFloat4.make(value.gbgb, dx.gbgb, dy.gbgb); } }
    property GradFloat4 gbbr { get { return GradFloat4.make(value.gbbr, dx.gbbr, dy.gbbr); } }
    property GradFloat4 gbbg { get { return GradFloat4.make(value.gbbg, dx.gbbg, dy.gbbg); } }
    property GradFloat4 gbbb { get { return GradFloat4.make(value.gbbb, dx.gbbb, dy.gbbb); } }
    property GradFloat4 brrr { get { return GradFloat4.make(value.brrr, dx.brrr, dy.brrr); } }
    property GradFloat4 brrg { get { return GradFloat4.make(value.brrg, dx.brrg, dy.brrg); } }
    property GradFloat4 brrb { get { return GradFloat4.make(value.brrb, dx.brrb, dy.brrb); } }
    property GradFloat4 brgr { get { return GradFloat4.make(value.brgr, dx.brgr, dy.brgr); } }
    property GradFloat4 brgg { get { return GradFloat4.make(value.brgg, dx.brgg, dy.brgg); } }
    property GradFloat4 brgb { get { return GradFloat4.make(value.brgb, dx.brgb, dy.brgb); } }
    property GradFloat4 brbr { get { return GradFloat4.make(value.brbr, dx.brbr, dy.brbr); } }
    property GradFloat4 brbg { get { return GradFloat4.make(value.brbg, dx.brbg, dy.brbg); } }
    property GradFloat4 brbb { get { return GradFloat4.make(value.brbb, dx.brbb, dy.brbb); } }
    property GradFloat4 bgrr { get { return GradFloat4.make(value.bgrr, dx.bgrr, dy.bgrr); } }
    property GradFloat4 bgrg { get { return GradFloat4.make(value.bgrg, dx.bgrg, dy.bgrg); } }
    property GradFloat4 bgrb { get { return GradFloat4.make(value.bgrb, dx.bgrb, dy.bgrb); } }
    property GradFloat4 bggr { get { return GradFloat4.make(value.bggr, dx.bggr, dy.bggr); } }
    property GradFloat4 bggg { get { return GradFloat4.make(value.bggg, dx.bggg, dy.bggg); } }
    property GradFloat4 bggb { get { return GradFloat4.make(value.bggb, dx.bggb, dy.bggb); } }
    property GradFloat4 bgbr { get { return GradFloat4.make(value.bgbr, dx.bgbr, dy.bgbr); } }
    property GradFloat4 bgbg { get { return GradFloat4.make(value.bgbg, dx.bgbg, dy.bgbg); } }
    property GradFloat4 bgbb { get { return GradFloat4.make(value.bgbb, dx.bgbb, dy.bgbb); } }
    property GradFloat4 bbrr { get { return GradFloat4.make(value.bbrr, dx.bbrr, dy.bbrr); } }
    property GradFloat4 bbrg { get { return GradFloat4.make(value.bbrg, dx.bbrg, dy.bbrg); } }
    property GradFloat4 bbrb { get { return GradFloat4.make(value.bbrb, dx.bbrb, dy.bbrb); } }
    property GradFloat4 bbgr { get { return GradFloat4.make(value.bbgr, dx.bbgr, dy.bbgr); } }
    property GradFloat4 bbgg { get { return GradFloat4.make(value.bbgg, dx.bbgg, dy.bbgg); } }
    property GradFloat4 bbgb { get { return GradFloat4.make(value.bbgb, dx.bbgb, dy.bbgb); } }
    property GradFloat4 bbbr { get { return GradFloat4.make(value.bbbr, dx.bbbr, dy.bbbr); } }
    property GradFloat4 bbbg { get { return GradFloat4.make(value.bbbg, dx.bbbg, dy.bbbg); } }
    property GradFloat4 bbbb { get { return GradFloat4.make(value.bbbb, dx.bbbb, dy.bbbb); } }
};

struct GradFloat4
{
    float4 value;
    float4 dx;
    float4 dy;

    __init() { value = float4(0.0); dx = float4(0.0); dy = float4(0.0); }

    static GradFloat4 make(float4 value_, float4 dx_, float4 dy_)
    {
        GradFloat4 result;
        result.value = value_;
        result.dx = dx_;
        result.dy = dy_;
        return result;
    }

    __implicit_conversion __init(float x) { value = float4(x); dx = float4(0.0); dy = float4(0.0); }
    __implicit_conversion __init(int x) { value = float4(float(x)); dx = float4(0.0); dy = float4(0.0); }
    __implicit_conversion __init(uint x) { value = float4(float(x)); dx = float4(0.0); dy = float4(0.0); }
    __implicit_conversion __init(float4 x) { value = x; dx = float4(0.0); dy = float4(0.0); }
    __implicit_conversion __init(GradFloat s) { value = float4(s.value); dx = float4(s.dx); dy = float4(s.dy); }
    __init(GradFloat a0, GradFloat a1, GradFloat a2, GradFloat a3) { value = float4(a0.value, a1.value, a2.value, a3.value); dx = float4(a0.dx, a1.dx, a2.dx, a3.dx); dy = float4(a0.dy, a1.dy, a2.dy, a3.dy); }
    __init(GradFloat a0, GradFloat a1, GradFloat2 a2) { value = float4(a0.value, a1.value, a2.value); dx = float4(a0.dx, a1.dx, a2.dx); dy = float4(a0.dy, a1.dy, a2.dy); }
    __init(GradFloat a0, GradFloat2 a1, GradFloat a2) { value = float4(a0.value, a1.value, a2.value); dx = float4(a0.dx, a1.dx, a2.dx); dy = float4(a0.dy, a1.dy, a2.dy); }
    __init(GradFloat a0, GradFloat3 a1) { value = float4(a0.value, a1.value); dx = float4(a0.dx, a1.dx); dy = float4(a0.dy, a1.dy); }
    __init(GradFloat2 a0, GradFloat a1, GradFloat a2) { value = float4(a0.value, a1.value, a2.value); dx = float4(a0.dx, a1.dx, a2.dx); dy = float4(a0.dy, a1.dy, a2.dy); }
    __init(GradFloat2 a0, GradFloat2 a1) { value = float4(a0.value, a1.value); dx = float4(a0.dx, a1.dx); dy = float4(a0.dy, a1.dy); }
    __init(GradFloat3 a0, GradFloat a1) { value = float4(a0.value, a1.value); dx = float4(a0.dx, a1.dx); dy = float4(a0.dy, a1.dy); }
    property GradFloat x { get { return GradFloat.make(value.x, dx.x, dy.x); } set { value.x = newValue.value; dx.x = newValue.dx; dy.x = newValue.dy; } }
    property GradFloat y { get { return GradFloat.make(value.y, dx.y, dy.y); } set { value.y = newValue.value; dx.y = newValue.dx; dy.y = newValue.dy; } }
    property GradFloat z { get { return GradFloat.make(value.z, dx.z, dy.z); } set { value.z = newValue.value; dx.z = newValue.dx; dy.z = newValue.dy; } }
    property GradFloat w { get { return GradFloat.make(value.w, dx.w, dy.w); } set { value.w = newValue.value; dx.w = newValue.dx; dy.w = newValue.dy; } }
    property GradFloat2 xx { get { return GradFloat2.make(value.xx, dx.xx, dy.xx); } }
    property GradFloat2 xy { get { return GradFloat2.make(value.xy, dx.xy, dy.xy); } set { value.xy = newValue.value; dx.xy = newValue.dx; dy.xy = newValue.dy; } }
    property GradFloat2 xz { get { return GradFloat2.make(value.xz, dx.xz, dy.xz); } set { value.xz = newValue.value; dx.xz = newValue.dx; dy.xz = newValue.dy; } }
    property GradFloat2 xw { get { return GradFloat2.make(value.xw, dx.xw, dy.xw); } set { value.xw = newValue.value; dx.xw = newValue.dx; dy.xw = newValue.dy; } }
    property GradFloat2 yx { get { return GradFloat2.make(value.yx, dx.yx, dy.yx); } set { value.yx = newValue.value; dx.yx = newValue.dx; dy.yx = newValue.dy; } }
    property GradFloat2 yy { get { return GradFloat2.make(value.yy, dx.yy, dy.yy); } }
    property GradFloat2 yz { get { return GradFloat2.make(value.yz, dx.yz, dy.yz); } set { value.yz = newValue.value; dx.yz = newValue.dx; dy.yz = newValue.dy; } }
    property GradFloat2 yw { get { return GradFloat2.make(value.yw, dx.yw, dy.yw); } set { value.yw = newValue.value; dx.yw = newValue.dx; dy.yw = newValue.dy; } }
    property GradFloat2 zx { get { return GradFloat2.make(value.zx, dx.zx, dy.zx); } set { value.zx = newValue.value; dx.zx = newValue.dx; dy.zx = newValue.dy; } }
    property GradFloat2 zy { get { return GradFloat2.make(value.zy, dx.zy, dy.zy); } set { value.zy = newValue.value; dx.zy = newValue.dx; dy.zy = newValue.dy; } }
    property GradFloat2 zz { get { return GradFloat2.make(value.zz, dx.zz, dy.zz); } }
    property GradFloat2 zw { get { return GradFloat2.make(value.zw, dx.zw, dy.zw); } set { value.zw = newValue.value; dx.zw = newValue.dx; dy.zw = newValue.dy; } }
    property GradFloat2 wx { get { return GradFloat2.make(value.wx, dx.wx, dy.wx); } set { value.wx = newValue.value; dx.wx = newValue.dx; dy.wx = newValue.dy; } }
    property GradFloat2 wy { get { return GradFloat2.make(value.wy, dx.wy, dy.wy); } set { value.wy = newValue.value; dx.wy = newValue.dx; dy.wy = newValue.dy; } }
    property GradFloat2 wz { get { return GradFloat2.make(value.wz, dx.wz, dy.wz); } set { value.wz = newValue.value; dx.wz = newValue.dx; dy.wz = newValue.dy; } }
    property GradFloat2 ww { get { return GradFloat2.make(value.ww, dx.ww, dy.ww); } }
    property GradFloat3 xxx { get { return GradFloat3.make(value.xxx, dx.xxx, dy.xxx); } }
    property GradFloat3 xxy { get { return GradFloat3.make(value.xxy, dx.xxy, dy.xxy); } }
    property GradFloat3 xxz { get { return GradFloat3.make(value.xxz, dx.xxz, dy.xxz); } }
    property GradFloat3 xxw { get { return GradFloat3.make(value.xxw, dx.xxw, dy.xxw); } }
    property GradFloat3 xyx { get { return GradFloat3.make(value.xyx, dx.xyx, dy.xyx); } }
    property GradFloat3 xyy { get { return GradFloat3.make(value.xyy, dx.xyy, dy.xyy); } }
    property GradFloat3 xyz { get { return GradFloat3.make(value.xyz, dx.xyz, dy.xyz); } set { value.xyz = newValue.value; dx.xyz = newValue.dx; dy.xyz = newValue.dy; } }
    property GradFloat3 xyw { get { return GradFloat3.make(value.xyw, dx.xyw, dy.xyw); } set { value.xyw = newValue.value; dx.xyw = newValue.dx; dy.xyw = newValue.dy; } }
    property GradFloat3 xzx { get { return GradFloat3.make(value.xzx, dx.xzx, dy.xzx); } }
    property GradFloat3 xzy { get { return GradFloat3.make(value.xzy, dx.xzy, dy.xzy); } set { value.xzy = newValue.value; dx.xzy = newValue.dx; dy.xzy = newValue.dy; } }
    property GradFloat3 xzz { get { return GradFloat3.make(value.xzz, dx.xzz, dy.xzz); } }
    property GradFloat3 xzw { get { return GradFloat3.make(value.xzw, dx.xzw, dy.xzw); } set { value.xzw = newValue.value; dx.xzw = newValue.dx; dy.xzw = newValue.dy; } }
    property GradFloat3 xwx { get { return GradFloat3.make(value.xwx, dx.xwx, dy.xwx); } }
    property GradFloat3 xwy { get { return GradFloat3.make(value.xwy, dx.xwy, dy.xwy); } set { value.xwy = newValue.value; dx.xwy = newValue.dx; dy.xwy = newValue.dy; } }
    property GradFloat3 xwz { get { return GradFloat3.make(value.xwz, dx.xwz, dy.xwz); } set { value.xwz = newValue.value; dx.xwz = newValue.dx; dy.xwz = newValue.dy; } }
    property GradFloat3 xww { get { return GradFloat3.make(value.xww, dx.xww, dy.xww); } }
    property GradFloat3 yxx { get { return GradFloat3.make(value.yxx, dx.yxx, dy.yxx); } }
    property GradFloat3 yxy { get { return GradFloat3.make(value.yxy, dx.yxy, dy.yxy); } }
    property GradFloat3 yxz { get { return GradFloat3.make(value.yxz, dx.yxz, dy.yxz); } set { value.yxz = newValue.value; dx.yxz = newValue.dx; dy.yxz = newValue.dy; } }
    property GradFloat3 yxw { get { return GradFloat3.make(value.yxw, dx.yxw, dy.yxw); } set { value.yxw = newValue.value; dx.yxw = newValue.dx; dy.yxw = newValue.dy; } }
    property GradFloat3 yyx { get { return GradFloat3.make(value.yyx, dx.yyx, dy.yyx); } }
    property GradFloat3 yyy { get { return GradFloat3.make(value.yyy, dx.yyy, dy.yyy); } }
    property GradFloat3 yyz { get { return GradFloat3.make(value.yyz, dx.yyz, dy.yyz); } }
    property GradFloat3 yyw { get { return GradFloat3.make(value.yyw, dx.yyw, dy.yyw); } }
    property GradFloat3 yzx { get { return GradFloat3.make(value.yzx, dx.yzx, dy.yzx); } set { value.yzx = newValue.value; dx.yzx = newValue.dx; dy.yzx = newValue.dy; } }
    property GradFloat3 yzy { get { return GradFloat3.make(value.yzy, dx.yzy, dy.yzy); } }
    property GradFloat3 yzz { get { return GradFloat3.make(value.yzz, dx.yzz, dy.yzz); } }
    property GradFloat3 yzw { get { return GradFloat3.make(value.yzw, dx.yzw, dy.yzw); } set { value.yzw = newValue.value; dx.yzw = newValue.dx; dy.yzw = newValue.dy; } }
    property GradFloat3 ywx { get { return GradFloat3.make(value.ywx, dx.ywx, dy.ywx); } set { value.ywx = newValue.value; dx.ywx = newValue.dx; dy.ywx = newValue.dy; } }
    property GradFloat3 ywy { get { return GradFloat3.make(value.ywy, dx.ywy, dy.ywy); } }
    property GradFloat3 ywz { get { return GradFloat3.make(value.ywz, dx.ywz, dy.ywz); } set { value.ywz = newValue.value; dx.ywz = newValue.dx; dy.ywz = newValue.dy; } }
    property GradFloat3 yww { get { return GradFloat3.make(value.yww, dx.yww, dy.yww); } }
    property GradFloat3 zxx { get { return GradFloat3.make(value.zxx, dx.zxx, dy.zxx); } }
    property GradFloat3 zxy { get { return GradFloat3.make(value.zxy, dx.zxy, dy.zxy); } set { value.zxy = newValue.value; dx.zxy = newValue.dx; dy.zxy = newValue.dy; } }
    property GradFloat3 zxz { get { return GradFloat3.make(value.zxz, dx.zxz, dy.zxz); } }
    property GradFloat3 zxw { get { return GradFloat3.make(value.zxw, dx.zxw, dy.zxw); } set { value.zxw = newValue.value; dx.zxw = newValue.dx; dy.zxw = newValue.dy; } }
    property GradFloat3 zyx { get { return GradFloat3.make(value.zyx, dx.zyx, dy.zyx); } set { value.zyx = newValue.value; dx.zyx = newValue.dx; dy.zyx = newValue.dy; } }
    property GradFloat3 zyy { get { return GradFloat3.make(value.zyy, dx.zyy, dy.zyy); } }
    property GradFloat3 zyz { get { return GradFloat3.make(value.zyz, dx.zyz, dy.zyz); } }
    property GradFloat3 zyw { get { return GradFloat3.make(value.zyw, dx.zyw, dy.zyw); } set { value.zyw = newValue.value; dx.zyw = newValue.dx; dy.zyw = newValue.dy; } }
    property GradFloat3 zzx { get { return GradFloat3.make(value.zzx, dx.zzx, dy.zzx); } }
    property GradFloat3 zzy { get { return GradFloat3.make(value.zzy, dx.zzy, dy.zzy); } }
    property GradFloat3 zzz { get { return GradFloat3.make(value.zzz, dx.zzz, dy.zzz); } }
    property GradFloat3 zzw { get { return GradFloat3.make(value.zzw, dx.zzw, dy.zzw); } }
    property GradFloat3 zwx { get { return GradFloat3.make(value.zwx, dx.zwx, dy.zwx); } set { value.zwx = newValue.value; dx.zwx = newValue.dx; dy.zwx = newValue.dy; } }
    property GradFloat3 zwy { get { return GradFloat3.make(value.zwy, dx.zwy, dy.zwy); } set { value.zwy = newValue.value; dx.zwy = newValue.dx; dy.zwy = newValue.dy; } }
    property GradFloat3 zwz { get { return GradFloat3.make(value.zwz, dx.zwz, dy.zwz); } }
    property GradFloat3 zww { get { return GradFloat3.make(value.zww, dx.zww, dy.zww); } }
    property GradFloat3 wxx { get { return GradFloat3.make(value.wxx, dx.wxx, dy.wxx); } }
    property GradFloat3 wxy { get { return GradFloat3.make(value.wxy, dx.wxy, dy.wxy); } set { value.wxy = newValue.value; dx.wxy = newValue.dx; dy.wxy = newValue.dy; } }
    property GradFloat3 wxz { get { return GradFloat3.make(value.wxz, dx.wxz, dy.wxz); } set { value.wxz = newValue.value; dx.wxz = newValue.dx; dy.wxz = newValue.dy; } }
    property GradFloat3 wxw { get { return GradFloat3.make(value.wxw, dx.wxw, dy.wxw); } }
    property GradFloat3 wyx { get { return GradFloat3.make(value.wyx, dx.wyx, dy.wyx); } set { value.wyx = newValue.value; dx.wyx = newValue.dx; dy.wyx = newValue.dy; } }
    property GradFloat3 wyy { get { return GradFloat3.make(value.wyy, dx.wyy, dy.wyy); } }
    property GradFloat3 wyz { get { return GradFloat3.make(value.wyz, dx.wyz, dy.wyz); } set { value.wyz = newValue.value; dx.wyz = newValue.dx; dy.wyz = newValue.dy; } }
    property GradFloat3 wyw { get { return GradFloat3.make(value.wyw, dx.wyw, dy.wyw); } }
    property GradFloat3 wzx { get { return GradFloat3.make(value.wzx, dx.wzx, dy.wzx); } set { value.wzx = newValue.value; dx.wzx = newValue.dx; dy.wzx = newValue.dy; } }
    property GradFloat3 wzy { get { return GradFloat3.make(value.wzy, dx.wzy, dy.wzy); } set { value.wzy = newValue.value; dx.wzy = newValue.dx; dy.wzy = newValue.dy; } }
    property GradFloat3 wzz { get { return GradFloat3.make(value.wzz, dx.wzz, dy.wzz); } }
    property GradFloat3 wzw { get { return GradFloat3.make(value.wzw, dx.wzw, dy.wzw); } }
    property GradFloat3 wwx { get { return GradFloat3.make(value.wwx, dx.wwx, dy.wwx); } }
    property GradFloat3 wwy { get { return GradFloat3.make(value.wwy, dx.wwy, dy.wwy); } }
    property GradFloat3 wwz { get { return GradFloat3.make(value.wwz, dx.wwz, dy.wwz); } }
    property GradFloat3 www { get { return GradFloat3.make(value.www, dx.www, dy.www); } }
    property GradFloat4 xxxx { get { return GradFloat4.make(value.xxxx, dx.xxxx, dy.xxxx); } }
    property GradFloat4 xxxy { get { return GradFloat4.make(value.xxxy, dx.xxxy, dy.xxxy); } }
    property GradFloat4 xxxz { get { return GradFloat4.make(value.xxxz, dx.xxxz, dy.xxxz); } }
    property GradFloat4 xxxw { get { return GradFloat4.make(value.xxxw, dx.xxxw, dy.xxxw); } }
    property GradFloat4 xxyx { get { return GradFloat4.make(value.xxyx, dx.xxyx, dy.xxyx); } }
    property GradFloat4 xxyy { get { return GradFloat4.make(value.xxyy, dx.xxyy, dy.xxyy); } }
    property GradFloat4 xxyz { get { return GradFloat4.make(value.xxyz, dx.xxyz, dy.xxyz); } }
    property GradFloat4 xxyw { get { return GradFloat4.make(value.xxyw, dx.xxyw, dy.xxyw); } }
    property GradFloat4 xxzx { get { return GradFloat4.make(value.xxzx, dx.xxzx, dy.xxzx); } }
    property GradFloat4 xxzy { get { return GradFloat4.make(value.xxzy, dx.xxzy, dy.xxzy); } }
    property GradFloat4 xxzz { get { return GradFloat4.make(value.xxzz, dx.xxzz, dy.xxzz); } }
    property GradFloat4 xxzw { get { return GradFloat4.make(value.xxzw, dx.xxzw, dy.xxzw); } }
    property GradFloat4 xxwx { get { return GradFloat4.make(value.xxwx, dx.xxwx, dy.xxwx); } }
    property GradFloat4 xxwy { get { return GradFloat4.make(value.xxwy, dx.xxwy, dy.xxwy); } }
    property GradFloat4 xxwz { get { return GradFloat4.make(value.xxwz, dx.xxwz, dy.xxwz); } }
    property GradFloat4 xxww { get { return GradFloat4.make(value.xxww, dx.xxww, dy.xxww); } }
    property GradFloat4 xyxx { get { return GradFloat4.make(value.xyxx, dx.xyxx, dy.xyxx); } }
    property GradFloat4 xyxy { get { return GradFloat4.make(value.xyxy, dx.xyxy, dy.xyxy); } }
    property GradFloat4 xyxz { get { return GradFloat4.make(value.xyxz, dx.xyxz, dy.xyxz); } }
    property GradFloat4 xyxw { get { return GradFloat4.make(value.xyxw, dx.xyxw, dy.xyxw); } }
    property GradFloat4 xyyx { get { return GradFloat4.make(value.xyyx, dx.xyyx, dy.xyyx); } }
    property GradFloat4 xyyy { get { return GradFloat4.make(value.xyyy, dx.xyyy, dy.xyyy); } }
    property GradFloat4 xyyz { get { return GradFloat4.make(value.xyyz, dx.xyyz, dy.xyyz); } }
    property GradFloat4 xyyw { get { return GradFloat4.make(value.xyyw, dx.xyyw, dy.xyyw); } }
    property GradFloat4 xyzx { get { return GradFloat4.make(value.xyzx, dx.xyzx, dy.xyzx); } }
    property GradFloat4 xyzy { get { return GradFloat4.make(value.xyzy, dx.xyzy, dy.xyzy); } }
    property GradFloat4 xyzz { get { return GradFloat4.make(value.xyzz, dx.xyzz, dy.xyzz); } }
    property GradFloat4 xyzw { get { return GradFloat4.make(value.xyzw, dx.xyzw, dy.xyzw); } set { value.xyzw = newValue.value; dx.xyzw = newValue.dx; dy.xyzw = newValue.dy; } }
    property GradFloat4 xywx { get { return GradFloat4.make(value.xywx, dx.xywx, dy.xywx); } }
    property GradFloat4 xywy { get { return GradFloat4.make(value.xywy, dx.xywy, dy.xywy); } }
    property GradFloat4 xywz { get { return GradFloat4.make(value.xywz, dx.xywz, dy.xywz); } set { value.xywz = newValue.value; dx.xywz = newValue.dx; dy.xywz = newValue.dy; } }
    property GradFloat4 xyww { get { return GradFloat4.make(value.xyww, dx.xyww, dy.xyww); } }
    property GradFloat4 xzxx { get { return GradFloat4.make(value.xzxx, dx.xzxx, dy.xzxx); } }
    property GradFloat4 xzxy { get { return GradFloat4.make(value.xzxy, dx.xzxy, dy.xzxy); } }
    property GradFloat4 xzxz { get { return GradFloat4.make(value.xzxz, dx.xzxz, dy.xzxz); } }
    property GradFloat4 xzxw { get { return GradFloat4.make(value.xzxw, dx.xzxw, dy.xzxw); } }
    property GradFloat4 xzyx { get { return GradFloat4.make(value.xzyx, dx.xzyx, dy.xzyx); } }
    property GradFloat4 xzyy { get { return GradFloat4.make(value.xzyy, dx.xzyy, dy.xzyy); } }
    property GradFloat4 xzyz { get { return GradFloat4.make(value.xzyz, dx.xzyz, dy.xzyz); } }
    property GradFloat4 xzyw { get { return GradFloat4.make(value.xzyw, dx.xzyw, dy.xzyw); } set { value.xzyw = newValue.value; dx.xzyw = newValue.dx; dy.xzyw = newValue.dy; } }
    property GradFloat4 xzzx { get { return GradFloat4.make(value.xzzx, dx.xzzx, dy.xzzx); } }
    property GradFloat4 xzzy { get { return GradFloat4.make(value.xzzy, dx.xzzy, dy.xzzy); } }
    property GradFloat4 xzzz { get { return GradFloat4.make(value.xzzz, dx.xzzz, dy.xzzz); } }
    property GradFloat4 xzzw { get { return GradFloat4.make(value.xzzw, dx.xzzw, dy.xzzw); } }
    property GradFloat4 xzwx { get { return GradFloat4.make(value.xzwx, dx.xzwx, dy.xzwx); } }
    property GradFloat4 xzwy { get { return GradFloat4.make(value.xzwy, dx.xzwy, dy.xzwy); } set { value.xzwy = newValue.value; dx.xzwy = newValue.dx; dy.xzwy = newValue.dy; } }
    property GradFloat4 xzwz { get { return GradFloat4.make(value.xzwz, dx.xzwz, dy.xzwz); } }
    property GradFloat4 xzww { get { return GradFloat4.make(value.xzww, dx.xzww, dy.xzww); } }
    property GradFloat4 xwxx { get { return GradFloat4.make(value.xwxx, dx.xwxx, dy.xwxx); } }
    property GradFloat4 xwxy { get { return GradFloat4.make(value.xwxy, dx.xwxy, dy.xwxy); } }
    property GradFloat4 xwxz { get { return GradFloat4.make(value.xwxz, dx.xwxz, dy.xwxz); } }
    property GradFloat4 xwxw { get { return GradFloat4.make(value.xwxw, dx.xwxw, dy.xwxw); } }
    property GradFloat4 xwyx { get { return GradFloat4.make(value.xwyx, dx.xwyx, dy.xwyx); } }
    property GradFloat4 xwyy { get { return GradFloat4.make(value.xwyy, dx.xwyy, dy.xwyy); } }
    property GradFloat4 xwyz { get { return GradFloat4.make(value.xwyz, dx.xwyz, dy.xwyz); } set { value.xwyz = newValue.value; dx.xwyz = newValue.dx; dy.xwyz = newValue.dy; } }
    property GradFloat4 xwyw { get { return GradFloat4.make(value.xwyw, dx.xwyw, dy.xwyw); } }
    property GradFloat4 xwzx { get { return GradFloat4.make(value.xwzx, dx.xwzx, dy.xwzx); } }
    property GradFloat4 xwzy { get { return GradFloat4.make(value.xwzy, dx.xwzy, dy.xwzy); } set { value.xwzy = newValue.value; dx.xwzy = newValue.dx; dy.xwzy = newValue.dy; } }
    property GradFloat4 xwzz { get { return GradFloat4.make(value.xwzz, dx.xwzz, dy.xwzz); } }
    property GradFloat4 xwzw { get { return GradFloat4.make(value.xwzw, dx.xwzw, dy.xwzw); } }
    property GradFloat4 xwwx { get { return GradFloat4.make(value.xwwx, dx.xwwx, dy.xwwx); } }
    property GradFloat4 xwwy { get { return GradFloat4.make(value.xwwy, dx.xwwy, dy.xwwy); } }
    property GradFloat4 xwwz { get { return GradFloat4.make(value.xwwz, dx.xwwz, dy.xwwz); } }
    property GradFloat4 xwww { get { return GradFloat4.make(value.xwww, dx.xwww, dy.xwww); } }
    property GradFloat4 yxxx { get { return GradFloat4.make(value.yxxx, dx.yxxx, dy.yxxx); } }
    property GradFloat4 yxxy { get { return GradFloat4.make(value.yxxy, dx.yxxy, dy.yxxy); } }
    property GradFloat4 yxxz { get { return GradFloat4.make(value.yxxz, dx.yxxz, dy.yxxz); } }
    property GradFloat4 yxxw { get { return GradFloat4.make(value.yxxw, dx.yxxw, dy.yxxw); } }
    property GradFloat4 yxyx { get { return GradFloat4.make(value.yxyx, dx.yxyx, dy.yxyx); } }
    property GradFloat4 yxyy { get { return GradFloat4.make(value.yxyy, dx.yxyy, dy.yxyy); } }
    property GradFloat4 yxyz { get { return GradFloat4.make(value.yxyz, dx.yxyz, dy.yxyz); } }
    property GradFloat4 yxyw { get { return GradFloat4.make(value.yxyw, dx.yxyw, dy.yxyw); } }
    property GradFloat4 yxzx { get { return GradFloat4.make(value.yxzx, dx.yxzx, dy.yxzx); } }
    property GradFloat4 yxzy { get { return GradFloat4.make(value.yxzy, dx.yxzy, dy.yxzy); } }
    property GradFloat4 yxzz { get { return GradFloat4.make(value.yxzz, dx.yxzz, dy.yxzz); } }
    property GradFloat4 yxzw { get { return GradFloat4.make(value.yxzw, dx.yxzw, dy.yxzw); } set { value.yxzw = newValue.value; dx.yxzw = newValue.dx; dy.yxzw = newValue.dy; } }
    property GradFloat4 yxwx { get { return GradFloat4.make(value.yxwx, dx.yxwx, dy.yxwx); } }
    property GradFloat4 yxwy { get { return GradFloat4.make(value.yxwy, dx.yxwy, dy.yxwy); } }
    property GradFloat4 yxwz { get { return GradFloat4.make(value.yxwz, dx.yxwz, dy.yxwz); } set { value.yxwz = newValue.value; dx.yxwz = newValue.dx; dy.yxwz = newValue.dy; } }
    property GradFloat4 yxww { get { return GradFloat4.make(value.yxww, dx.yxww, dy.yxww); } }
    property GradFloat4 yyxx { get { return GradFloat4.make(value.yyxx, dx.yyxx, dy.yyxx); } }
    property GradFloat4 yyxy { get { return GradFloat4.make(value.yyxy, dx.yyxy, dy.yyxy); } }
    property GradFloat4 yyxz { get { return GradFloat4.make(value.yyxz, dx.yyxz, dy.yyxz); } }
    property GradFloat4 yyxw { get { return GradFloat4.make(value.yyxw, dx.yyxw, dy.yyxw); } }
    property GradFloat4 yyyx { get { return GradFloat4.make(value.yyyx, dx.yyyx, dy.yyyx); } }
    property GradFloat4 yyyy { get { return GradFloat4.make(value.yyyy, dx.yyyy, dy.yyyy); } }
    property GradFloat4 yyyz { get { return GradFloat4.make(value.yyyz, dx.yyyz, dy.yyyz); } }
    property GradFloat4 yyyw { get { return GradFloat4.make(value.yyyw, dx.yyyw, dy.yyyw); } }
    property GradFloat4 yyzx { get { return GradFloat4.make(value.yyzx, dx.yyzx, dy.yyzx); } }
    property GradFloat4 yyzy { get { return GradFloat4.make(value.yyzy, dx.yyzy, dy.yyzy); } }
    property GradFloat4 yyzz { get { return GradFloat4.make(value.yyzz, dx.yyzz, dy.yyzz); } }
    property GradFloat4 yyzw { get { return GradFloat4.make(value.yyzw, dx.yyzw, dy.yyzw); } }
    property GradFloat4 yywx { get { return GradFloat4.make(value.yywx, dx.yywx, dy.yywx); } }
    property GradFloat4 yywy { get { return GradFloat4.make(value.yywy, dx.yywy, dy.yywy); } }
    property GradFloat4 yywz { get { return GradFloat4.make(value.yywz, dx.yywz, dy.yywz); } }
    property GradFloat4 yyww { get { return GradFloat4.make(value.yyww, dx.yyww, dy.yyww); } }
    property GradFloat4 yzxx { get { return GradFloat4.make(value.yzxx, dx.yzxx, dy.yzxx); } }
    property GradFloat4 yzxy { get { return GradFloat4.make(value.yzxy, dx.yzxy, dy.yzxy); } }
    property GradFloat4 yzxz { get { return GradFloat4.make(value.yzxz, dx.yzxz, dy.yzxz); } }
    property GradFloat4 yzxw { get { return GradFloat4.make(value.yzxw, dx.yzxw, dy.yzxw); } set { value.yzxw = newValue.value; dx.yzxw = newValue.dx; dy.yzxw = newValue.dy; } }
    property GradFloat4 yzyx { get { return GradFloat4.make(value.yzyx, dx.yzyx, dy.yzyx); } }
    property GradFloat4 yzyy { get { return GradFloat4.make(value.yzyy, dx.yzyy, dy.yzyy); } }
    property GradFloat4 yzyz { get { return GradFloat4.make(value.yzyz, dx.yzyz, dy.yzyz); } }
    property GradFloat4 yzyw { get { return GradFloat4.make(value.yzyw, dx.yzyw, dy.yzyw); } }
    property GradFloat4 yzzx { get { return GradFloat4.make(value.yzzx, dx.yzzx, dy.yzzx); } }
    property GradFloat4 yzzy { get { return GradFloat4.make(value.yzzy, dx.yzzy, dy.yzzy); } }
    property GradFloat4 yzzz { get { return GradFloat4.make(value.yzzz, dx.yzzz, dy.yzzz); } }
    property GradFloat4 yzzw { get { return GradFloat4.make(value.yzzw, dx.yzzw, dy.yzzw); } }
    property GradFloat4 yzwx { get { return GradFloat4.make(value.yzwx, dx.yzwx, dy.yzwx); } set { value.yzwx = newValue.value; dx.yzwx = newValue.dx; dy.yzwx = newValue.dy; } }
    property GradFloat4 yzwy { get { return GradFloat4.make(value.yzwy, dx.yzwy, dy.yzwy); } }
    property GradFloat4 yzwz { get { return GradFloat4.make(value.yzwz, dx.yzwz, dy.yzwz); } }
    property GradFloat4 yzww { get { return GradFloat4.make(value.yzww, dx.yzww, dy.yzww); } }
    property GradFloat4 ywxx { get { return GradFloat4.make(value.ywxx, dx.ywxx, dy.ywxx); } }
    property GradFloat4 ywxy { get { return GradFloat4.make(value.ywxy, dx.ywxy, dy.ywxy); } }
    property GradFloat4 ywxz { get { return GradFloat4.make(value.ywxz, dx.ywxz, dy.ywxz); } set { value.ywxz = newValue.value; dx.ywxz = newValue.dx; dy.ywxz = newValue.dy; } }
    property GradFloat4 ywxw { get { return GradFloat4.make(value.ywxw, dx.ywxw, dy.ywxw); } }
    property GradFloat4 ywyx { get { return GradFloat4.make(value.ywyx, dx.ywyx, dy.ywyx); } }
    property GradFloat4 ywyy { get { return GradFloat4.make(value.ywyy, dx.ywyy, dy.ywyy); } }
    property GradFloat4 ywyz { get { return GradFloat4.make(value.ywyz, dx.ywyz, dy.ywyz); } }
    property GradFloat4 ywyw { get { return GradFloat4.make(value.ywyw, dx.ywyw, dy.ywyw); } }
    property GradFloat4 ywzx { get { return GradFloat4.make(value.ywzx, dx.ywzx, dy.ywzx); } set { value.ywzx = newValue.value; dx.ywzx = newValue.dx; dy.ywzx = newValue.dy; } }
    property GradFloat4 ywzy { get { return GradFloat4.make(value.ywzy, dx.ywzy, dy.ywzy); } }
    property GradFloat4 ywzz { get { return GradFloat4.make(value.ywzz, dx.ywzz, dy.ywzz); } }
    property GradFloat4 ywzw { get { return GradFloat4.make(value.ywzw, dx.ywzw, dy.ywzw); } }
    property GradFloat4 ywwx { get { return GradFloat4.make(value.ywwx, dx.ywwx, dy.ywwx); } }
    property GradFloat4 ywwy { get { return GradFloat4.make(value.ywwy, dx.ywwy, dy.ywwy); } }
    property GradFloat4 ywwz { get { return GradFloat4.make(value.ywwz, dx.ywwz, dy.ywwz); } }
    property GradFloat4 ywww { get { return GradFloat4.make(value.ywww, dx.ywww, dy.ywww); } }
    property GradFloat4 zxxx { get { return GradFloat4.make(value.zxxx, dx.zxxx, dy.zxxx); } }
    property GradFloat4 zxxy { get { return GradFloat4.make(value.zxxy, dx.zxxy, dy.zxxy); } }
    property GradFloat4 zxxz { get { return GradFloat4.make(value.zxxz, dx.zxxz, dy.zxxz); } }
    property GradFloat4 zxxw { get { return GradFloat4.make(value.zxxw, dx.zxxw, dy.zxxw); } }
    property GradFloat4 zxyx { get { return GradFloat4.make(value.zxyx, dx.zxyx, dy.zxyx); } }
    property GradFloat4 zxyy { get { return GradFloat4.make(value.zxyy, dx.zxyy, dy.zxyy); } }
    property GradFloat4 zxyz { get { return GradFloat4.make(value.zxyz, dx.zxyz, dy.zxyz); } }
    property GradFloat4 zxyw { get { return GradFloat4.make(value.zxyw, dx.zxyw, dy.zxyw); } set { value.zxyw = newValue.value; dx.zxyw = newValue.dx; dy.zxyw = newValue.dy; } }
    property GradFloat4 zxzx { get { return GradFloat4.make(value.zxzx, dx.zxzx, dy.zxzx); } }
    property GradFloat4 zxzy { get { return GradFloat4.make(value.zxzy, dx.zxzy, dy.zxzy); } }
    property GradFloat4 zxzz { get { return GradFloat4.make(value.zxzz, dx.zxzz, dy.zxzz); } }
    property GradFloat4 zxzw { get { return GradFloat4.make(value.zxzw, dx.zxzw, dy.zxzw); } }
    property GradFloat4 zxwx { get { return GradFloat4.make(value.zxwx, dx.zxwx, dy.zxwx); } }
    property GradFloat4 zxwy { get { return GradFloat4.make(value.zxwy, dx.zxwy, dy.zxwy); } set { value.zxwy = newValue.value; dx.zxwy = newValue.dx; dy.zxwy = newValue.dy; } }
    property GradFloat4 zxwz { get { return GradFloat4.make(value.zxwz, dx.zxwz, dy.zxwz); } }
    property GradFloat4 zxww { get { return GradFloat4.make(value.zxww, dx.zxww, dy.zxww); } }
    property GradFloat4 zyxx { get { return GradFloat4.make(value.zyxx, dx.zyxx, dy.zyxx); } }
    property GradFloat4 zyxy { get { return GradFloat4.make(value.zyxy, dx.zyxy, dy.zyxy); } }
    property GradFloat4 zyxz { get { return GradFloat4.make(value.zyxz, dx.zyxz, dy.zyxz); } }
    property GradFloat4 zyxw { get { return GradFloat4.make(value.zyxw, dx.zyxw, dy.zyxw); } set { value.zyxw = newValue.value; dx.zyxw = newValue.dx; dy.zyxw = newValue.dy; } }
    property GradFloat4 zyyx { get { return GradFloat4.make(value.zyyx, dx.zyyx, dy.zyyx); } }
    property GradFloat4 zyyy { get { return GradFloat4.make(value.zyyy, dx.zyyy, dy.zyyy); } }
    property GradFloat4 zyyz { get { return GradFloat4.make(value.zyyz, dx.zyyz, dy.zyyz); } }
    property GradFloat4 zyyw { get { return GradFloat4.make(value.zyyw, dx.zyyw, dy.zyyw); } }
    property GradFloat4 zyzx { get { return GradFloat4.make(value.zyzx, dx.zyzx, dy.zyzx); } }
    property GradFloat4 zyzy { get { return GradFloat4.make(value.zyzy, dx.zyzy, dy.zyzy); } }
    property GradFloat4 zyzz { get { return GradFloat4.make(value.zyzz, dx.zyzz, dy.zyzz); } }
    property GradFloat4 zyzw { get { return GradFloat4.make(value.zyzw, dx.zyzw, dy.zyzw); } }
    property GradFloat4 zywx { get { return GradFloat4.make(value.zywx, dx.zywx, dy.zywx); } set { value.zywx = newValue.value; dx.zywx = newValue.dx; dy.zywx = newValue.dy; } }
    property GradFloat4 zywy { get { return GradFloat4.make(value.zywy, dx.zywy, dy.zywy); } }
    property GradFloat4 zywz { get { return GradFloat4.make(value.zywz, dx.zywz, dy.zywz); } }
    property GradFloat4 zyww { get { return GradFloat4.make(value.zyww, dx.zyww, dy.zyww); } }
    property GradFloat4 zzxx { get { return GradFloat4.make(value.zzxx, dx.zzxx, dy.zzxx); } }
    property GradFloat4 zzxy { get { return GradFloat4.make(value.zzxy, dx.zzxy, dy.zzxy); } }
    property GradFloat4 zzxz { get { return GradFloat4.make(value.zzxz, dx.zzxz, dy.zzxz); } }
    property GradFloat4 zzxw { get { return GradFloat4.make(value.zzxw, dx.zzxw, dy.zzxw); } }
    property GradFloat4 zzyx { get { return GradFloat4.make(value.zzyx, dx.zzyx, dy.zzyx); } }
    property GradFloat4 zzyy { get { return GradFloat4.make(value.zzyy, dx.zzyy, dy.zzyy); } }
    property GradFloat4 zzyz { get { return GradFloat4.make(value.zzyz, dx.zzyz, dy.zzyz); } }
    property GradFloat4 zzyw { get { return GradFloat4.make(value.zzyw, dx.zzyw, dy.zzyw); } }
    property GradFloat4 zzzx { get { return GradFloat4.make(value.zzzx, dx.zzzx, dy.zzzx); } }
    property GradFloat4 zzzy { get { return GradFloat4.make(value.zzzy, dx.zzzy, dy.zzzy); } }
    property GradFloat4 zzzz { get { return GradFloat4.make(value.zzzz, dx.zzzz, dy.zzzz); } }
    property GradFloat4 zzzw { get { return GradFloat4.make(value.zzzw, dx.zzzw, dy.zzzw); } }
    property GradFloat4 zzwx { get { return GradFloat4.make(value.zzwx, dx.zzwx, dy.zzwx); } }
    property GradFloat4 zzwy { get { return GradFloat4.make(value.zzwy, dx.zzwy, dy.zzwy); } }
    property GradFloat4 zzwz { get { return GradFloat4.make(value.zzwz, dx.zzwz, dy.zzwz); } }
    property GradFloat4 zzww { get { return GradFloat4.make(value.zzww, dx.zzww, dy.zzww); } }
    property GradFloat4 zwxx { get { return GradFloat4.make(value.zwxx, dx.zwxx, dy.zwxx); } }
    property GradFloat4 zwxy { get { return GradFloat4.make(value.zwxy, dx.zwxy, dy.zwxy); } set { value.zwxy = newValue.value; dx.zwxy = newValue.dx; dy.zwxy = newValue.dy; } }
    property GradFloat4 zwxz { get { return GradFloat4.make(value.zwxz, dx.zwxz, dy.zwxz); } }
    property GradFloat4 zwxw { get { return GradFloat4.make(value.zwxw, dx.zwxw, dy.zwxw); } }
    property GradFloat4 zwyx { get { return GradFloat4.make(value.zwyx, dx.zwyx, dy.zwyx); } set { value.zwyx = newValue.value; dx.zwyx = newValue.dx; dy.zwyx = newValue.dy; } }
    property GradFloat4 zwyy { get { return GradFloat4.make(value.zwyy, dx.zwyy, dy.zwyy); } }
    property GradFloat4 zwyz { get { return GradFloat4.make(value.zwyz, dx.zwyz, dy.zwyz); } }
    property GradFloat4 zwyw { get { return GradFloat4.make(value.zwyw, dx.zwyw, dy.zwyw); } }
    property GradFloat4 zwzx { get { return GradFloat4.make(value.zwzx, dx.zwzx, dy.zwzx); } }
    property GradFloat4 zwzy { get { return GradFloat4.make(value.zwzy, dx.zwzy, dy.zwzy); } }
    property GradFloat4 zwzz { get { return GradFloat4.make(value.zwzz, dx.zwzz, dy.zwzz); } }
    property GradFloat4 zwzw { get { return GradFloat4.make(value.zwzw, dx.zwzw, dy.zwzw); } }
    property GradFloat4 zwwx { get { return GradFloat4.make(value.zwwx, dx.zwwx, dy.zwwx); } }
    property GradFloat4 zwwy { get { return GradFloat4.make(value.zwwy, dx.zwwy, dy.zwwy); } }
    property GradFloat4 zwwz { get { return GradFloat4.make(value.zwwz, dx.zwwz, dy.zwwz); } }
    property GradFloat4 zwww { get { return GradFloat4.make(value.zwww, dx.zwww, dy.zwww); } }
    property GradFloat4 wxxx { get { return GradFloat4.make(value.wxxx, dx.wxxx, dy.wxxx); } }
    property GradFloat4 wxxy { get { return GradFloat4.make(value.wxxy, dx.wxxy, dy.wxxy); } }
    property GradFloat4 wxxz { get { return GradFloat4.make(value.wxxz, dx.wxxz, dy.wxxz); } }
    property GradFloat4 wxxw { get { return GradFloat4.make(value.wxxw, dx.wxxw, dy.wxxw); } }
    property GradFloat4 wxyx { get { return GradFloat4.make(value.wxyx, dx.wxyx, dy.wxyx); } }
    property GradFloat4 wxyy { get { return GradFloat4.make(value.wxyy, dx.wxyy, dy.wxyy); } }
    property GradFloat4 wxyz { get { return GradFloat4.make(value.wxyz, dx.wxyz, dy.wxyz); } set { value.wxyz = newValue.value; dx.wxyz = newValue.dx; dy.wxyz = newValue.dy; } }
    property GradFloat4 wxyw { get { return GradFloat4.make(value.wxyw, dx.wxyw, dy.wxyw); } }
    property GradFloat4 wxzx { get { return GradFloat4.make(value.wxzx, dx.wxzx, dy.wxzx); } }
    property GradFloat4 wxzy { get { return GradFloat4.make(value.wxzy, dx.wxzy, dy.wxzy); } set { value.wxzy = newValue.value; dx.wxzy = newValue.dx; dy.wxzy = newValue.dy; } }
    property GradFloat4 wxzz { get { return GradFloat4.make(value.wxzz, dx.wxzz, dy.wxzz); } }
    property GradFloat4 wxzw { get { return GradFloat4.make(value.wxzw, dx.wxzw, dy.wxzw); } }
    property GradFloat4 wxwx { get { return GradFloat4.make(value.wxwx, dx.wxwx, dy.wxwx); } }
    property GradFloat4 wxwy { get { return GradFloat4.make(value.wxwy, dx.wxwy, dy.wxwy); } }
    property GradFloat4 wxwz { get { return GradFloat4.make(value.wxwz, dx.wxwz, dy.wxwz); } }
    property GradFloat4 wxww { get { return GradFloat4.make(value.wxww, dx.wxww, dy.wxww); } }
    property GradFloat4 wyxx { get { return GradFloat4.make(value.wyxx, dx.wyxx, dy.wyxx); } }
    property GradFloat4 wyxy { get { return GradFloat4.make(value.wyxy, dx.wyxy, dy.wyxy); } }
    property GradFloat4 wyxz { get { return GradFloat4.make(value.wyxz, dx.wyxz, dy.wyxz); } set { value.wyxz = newValue.value; dx.wyxz = newValue.dx; dy.wyxz = newValue.dy; } }
    property GradFloat4 wyxw { get { return GradFloat4.make(value.wyxw, dx.wyxw, dy.wyxw); } }
    property GradFloat4 wyyx { get { return GradFloat4.make(value.wyyx, dx.wyyx, dy.wyyx); } }
    property GradFloat4 wyyy { get { return GradFloat4.make(value.wyyy, dx.wyyy, dy.wyyy); } }
    property GradFloat4 wyyz { get { return GradFloat4.make(value.wyyz, dx.wyyz, dy.wyyz); } }
    property GradFloat4 wyyw { get { return GradFloat4.make(value.wyyw, dx.wyyw, dy.wyyw); } }
    property GradFloat4 wyzx { get { return GradFloat4.make(value.wyzx, dx.wyzx, dy.wyzx); } set { value.wyzx = newValue.value; dx.wyzx = newValue.dx; dy.wyzx = newValue.dy; } }
    property GradFloat4 wyzy { get { return GradFloat4.make(value.wyzy, dx.wyzy, dy.wyzy); } }
    property GradFloat4 wyzz { get { return GradFloat4.make(value.wyzz, dx.wyzz, dy.wyzz); } }
    property GradFloat4 wyzw { get { return GradFloat4.make(value.wyzw, dx.wyzw, dy.wyzw); } }
    property GradFloat4 wywx { get { return GradFloat4.make(value.wywx, dx.wywx, dy.wywx); } }
    property GradFloat4 wywy { get { return GradFloat4.make(value.wywy, dx.wywy, dy.wywy); } }
    property GradFloat4 wywz { get { return GradFloat4.make(value.wywz, dx.wywz, dy.wywz); } }
    property GradFloat4 wyww { get { return GradFloat4.make(value.wyww, dx.wyww, dy.wyww); } }
    property GradFloat4 wzxx { get { return GradFloat4.make(value.wzxx, dx.wzxx, dy.wzxx); } }
    property GradFloat4 wzxy { get { return GradFloat4.make(value.wzxy, dx.wzxy, dy.wzxy); } set { value.wzxy = newValue.value; dx.wzxy = newValue.dx; dy.wzxy = newValue.dy; } }
    property GradFloat4 wzxz { get { return GradFloat4.make(value.wzxz, dx.wzxz, dy.wzxz); } }
    property GradFloat4 wzxw { get { return GradFloat4.make(value.wzxw, dx.wzxw, dy.wzxw); } }
    property GradFloat4 wzyx { get { return GradFloat4.make(value.wzyx, dx.wzyx, dy.wzyx); } set { value.wzyx = newValue.value; dx.wzyx = newValue.dx; dy.wzyx = newValue.dy; } }
    property GradFloat4 wzyy { get { return GradFloat4.make(value.wzyy, dx.wzyy, dy.wzyy); } }
    property GradFloat4 wzyz { get { return GradFloat4.make(value.wzyz, dx.wzyz, dy.wzyz); } }
    property GradFloat4 wzyw { get { return GradFloat4.make(value.wzyw, dx.wzyw, dy.wzyw); } }
    property GradFloat4 wzzx { get { return GradFloat4.make(value.wzzx, dx.wzzx, dy.wzzx); } }
    property GradFloat4 wzzy { get { return GradFloat4.make(value.wzzy, dx.wzzy, dy.wzzy); } }
    property GradFloat4 wzzz { get { return GradFloat4.make(value.wzzz, dx.wzzz, dy.wzzz); } }
    property GradFloat4 wzzw { get { return GradFloat4.make(value.wzzw, dx.wzzw, dy.wzzw); } }
    property GradFloat4 wzwx { get { return GradFloat4.make(value.wzwx, dx.wzwx, dy.wzwx); } }
    property GradFloat4 wzwy { get { return GradFloat4.make(value.wzwy, dx.wzwy, dy.wzwy); } }
    property GradFloat4 wzwz { get { return GradFloat4.make(value.wzwz, dx.wzwz, dy.wzwz); } }
    property GradFloat4 wzww { get { return GradFloat4.make(value.wzww, dx.wzww, dy.wzww); } }
    property GradFloat4 wwxx { get { return GradFloat4.make(value.wwxx, dx.wwxx, dy.wwxx); } }
    property GradFloat4 wwxy { get { return GradFloat4.make(value.wwxy, dx.wwxy, dy.wwxy); } }
    property GradFloat4 wwxz { get { return GradFloat4.make(value.wwxz, dx.wwxz, dy.wwxz); } }
    property GradFloat4 wwxw { get { return GradFloat4.make(value.wwxw, dx.wwxw, dy.wwxw); } }
    property GradFloat4 wwyx { get { return GradFloat4.make(value.wwyx, dx.wwyx, dy.wwyx); } }
    property GradFloat4 wwyy { get { return GradFloat4.make(value.wwyy, dx.wwyy, dy.wwyy); } }
    property GradFloat4 wwyz { get { return GradFloat4.make(value.wwyz, dx.wwyz, dy.wwyz); } }
    property GradFloat4 wwyw { get { return GradFloat4.make(value.wwyw, dx.wwyw, dy.wwyw); } }
    property GradFloat4 wwzx { get { return GradFloat4.make(value.wwzx, dx.wwzx, dy.wwzx); } }
    property GradFloat4 wwzy { get { return GradFloat4.make(value.wwzy, dx.wwzy, dy.wwzy); } }
    property GradFloat4 wwzz { get { return GradFloat4.make(value.wwzz, dx.wwzz, dy.wwzz); } }
    property GradFloat4 wwzw { get { return GradFloat4.make(value.wwzw, dx.wwzw, dy.wwzw); } }
    property GradFloat4 wwwx { get { return GradFloat4.make(value.wwwx, dx.wwwx, dy.wwwx); } }
    property GradFloat4 wwwy { get { return GradFloat4.make(value.wwwy, dx.wwwy, dy.wwwy); } }
    property GradFloat4 wwwz { get { return GradFloat4.make(value.wwwz, dx.wwwz, dy.wwwz); } }
    property GradFloat4 wwww { get { return GradFloat4.make(value.wwww, dx.wwww, dy.wwww); } }
    property GradFloat r { get { return GradFloat.make(value.r, dx.r, dy.r); } set { value.r = newValue.value; dx.r = newValue.dx; dy.r = newValue.dy; } }
    property GradFloat g { get { return GradFloat.make(value.g, dx.g, dy.g); } set { value.g = newValue.value; dx.g = newValue.dx; dy.g = newValue.dy; } }
    property GradFloat b { get { return GradFloat.make(value.b, dx.b, dy.b); } set { value.b = newValue.value; dx.b = newValue.dx; dy.b = newValue.dy; } }
    property GradFloat a { get { return GradFloat.make(value.a, dx.a, dy.a); } set { value.a = newValue.value; dx.a = newValue.dx; dy.a = newValue.dy; } }
    property GradFloat2 rr { get { return GradFloat2.make(value.rr, dx.rr, dy.rr); } }
    property GradFloat2 rg { get { return GradFloat2.make(value.rg, dx.rg, dy.rg); } set { value.rg = newValue.value; dx.rg = newValue.dx; dy.rg = newValue.dy; } }
    property GradFloat2 rb { get { return GradFloat2.make(value.rb, dx.rb, dy.rb); } set { value.rb = newValue.value; dx.rb = newValue.dx; dy.rb = newValue.dy; } }
    property GradFloat2 ra { get { return GradFloat2.make(value.ra, dx.ra, dy.ra); } set { value.ra = newValue.value; dx.ra = newValue.dx; dy.ra = newValue.dy; } }
    property GradFloat2 gr { get { return GradFloat2.make(value.gr, dx.gr, dy.gr); } set { value.gr = newValue.value; dx.gr = newValue.dx; dy.gr = newValue.dy; } }
    property GradFloat2 gg { get { return GradFloat2.make(value.gg, dx.gg, dy.gg); } }
    property GradFloat2 gb { get { return GradFloat2.make(value.gb, dx.gb, dy.gb); } set { value.gb = newValue.value; dx.gb = newValue.dx; dy.gb = newValue.dy; } }
    property GradFloat2 ga { get { return GradFloat2.make(value.ga, dx.ga, dy.ga); } set { value.ga = newValue.value; dx.ga = newValue.dx; dy.ga = newValue.dy; } }
    property GradFloat2 br { get { return GradFloat2.make(value.br, dx.br, dy.br); } set { value.br = newValue.value; dx.br = newValue.dx; dy.br = newValue.dy; } }
    property GradFloat2 bg { get { return GradFloat2.make(value.bg, dx.bg, dy.bg); } set { value.bg = newValue.value; dx.bg = newValue.dx; dy.bg = newValue.dy; } }
    property GradFloat2 bb { get { return GradFloat2.make(value.bb, dx.bb, dy.bb); } }
    property GradFloat2 ba { get { return GradFloat2.make(value.ba, dx.ba, dy.ba); } set { value.ba = newValue.value; dx.ba = newValue.dx; dy.ba = newValue.dy; } }
    property GradFloat2 ar { get { return GradFloat2.make(value.ar, dx.ar, dy.ar); } set { value.ar = newValue.value; dx.ar = newValue.dx; dy.ar = newValue.dy; } }
    property GradFloat2 ag { get { return GradFloat2.make(value.ag, dx.ag, dy.ag); } set { value.ag = newValue.value; dx.ag = newValue.dx; dy.ag = newValue.dy; } }
    property GradFloat2 ab { get { return GradFloat2.make(value.ab, dx.ab, dy.ab); } set { value.ab = newValue.value; dx.ab = newValue.dx; dy.ab = newValue.dy; } }
    property GradFloat2 aa { get { return GradFloat2.make(value.aa, dx.aa, dy.aa); } }
    property GradFloat3 rrr { get { return GradFloat3.make(value.rrr, dx.rrr, dy.rrr); } }
    property GradFloat3 rrg { get { return GradFloat3.make(value.rrg, dx.rrg, dy.rrg); } }
    property GradFloat3 rrb { get { return GradFloat3.make(value.rrb, dx.rrb, dy.rrb); } }
    property GradFloat3 rra { get { return GradFloat3.make(value.rra, dx.rra, dy.rra); } }
    property GradFloat3 rgr { get { return GradFloat3.make(value.rgr, dx.rgr, dy.rgr); } }
    property GradFloat3 rgg { get { return GradFloat3.make(value.rgg, dx.rgg, dy.rgg); } }
    property GradFloat3 rgb { get { return GradFloat3.make(value.rgb, dx.rgb, dy.rgb); } set { value.rgb = newValue.value; dx.rgb = newValue.dx; dy.rgb = newValue.dy; } }
    property GradFloat3 rga { get { return GradFloat3.make(value.rga, dx.rga, dy.rga); } set { value.rga = newValue.value; dx.rga = newValue.dx; dy.rga = newValue.dy; } }
    property GradFloat3 rbr { get { return GradFloat3.make(value.rbr, dx.rbr, dy.rbr); } }
    property GradFloat3 rbg { get { return GradFloat3.make(value.rbg, dx.rbg, dy.rbg); } set { value.rbg = newValue.value; dx.rbg = newValue.dx; dy.rbg = newValue.dy; } }
    property GradFloat3 rbb { get { return GradFloat3.make(value.rbb, dx.rbb, dy.rbb); } }
    property GradFloat3 rba { get { return GradFloat3.make(value.rba, dx.rba, dy.rba); } set { value.rba = newValue.value; dx.rba = newValue.dx; dy.rba = newValue.dy; } }
    property GradFloat3 rar { get { return GradFloat3.make(value.rar, dx.rar, dy.rar); } }
    property GradFloat3 rag { get { return GradFloat3.make(value.rag, dx.rag, dy.rag); } set { value.rag = newValue.value; dx.rag = newValue.dx; dy.rag = newValue.dy; } }
    property GradFloat3 rab { get { return GradFloat3.make(value.rab, dx.rab, dy.rab); } set { value.rab = newValue.value; dx.rab = newValue.dx; dy.rab = newValue.dy; } }
    property GradFloat3 raa { get { return GradFloat3.make(value.raa, dx.raa, dy.raa); } }
    property GradFloat3 grr { get { return GradFloat3.make(value.grr, dx.grr, dy.grr); } }
    property GradFloat3 grg { get { return GradFloat3.make(value.grg, dx.grg, dy.grg); } }
    property GradFloat3 grb { get { return GradFloat3.make(value.grb, dx.grb, dy.grb); } set { value.grb = newValue.value; dx.grb = newValue.dx; dy.grb = newValue.dy; } }
    property GradFloat3 gra { get { return GradFloat3.make(value.gra, dx.gra, dy.gra); } set { value.gra = newValue.value; dx.gra = newValue.dx; dy.gra = newValue.dy; } }
    property GradFloat3 ggr { get { return GradFloat3.make(value.ggr, dx.ggr, dy.ggr); } }
    property GradFloat3 ggg { get { return GradFloat3.make(value.ggg, dx.ggg, dy.ggg); } }
    property GradFloat3 ggb { get { return GradFloat3.make(value.ggb, dx.ggb, dy.ggb); } }
    property GradFloat3 gga { get { return GradFloat3.make(value.gga, dx.gga, dy.gga); } }
    property GradFloat3 gbr { get { return GradFloat3.make(value.gbr, dx.gbr, dy.gbr); } set { value.gbr = newValue.value; dx.gbr = newValue.dx; dy.gbr = newValue.dy; } }
    property GradFloat3 gbg { get { return GradFloat3.make(value.gbg, dx.gbg, dy.gbg); } }
    property GradFloat3 gbb { get { return GradFloat3.make(value.gbb, dx.gbb, dy.gbb); } }
    property GradFloat3 gba { get { return GradFloat3.make(value.gba, dx.gba, dy.gba); } set { value.gba = newValue.value; dx.gba = newValue.dx; dy.gba = newValue.dy; } }
    property GradFloat3 gar { get { return GradFloat3.make(value.gar, dx.gar, dy.gar); } set { value.gar = newValue.value; dx.gar = newValue.dx; dy.gar = newValue.dy; } }
    property GradFloat3 gag { get { return GradFloat3.make(value.gag, dx.gag, dy.gag); } }
    property GradFloat3 gab { get { return GradFloat3.make(value.gab, dx.gab, dy.gab); } set { value.gab = newValue.value; dx.gab = newValue.dx; dy.gab = newValue.dy; } }
    property GradFloat3 gaa { get { return GradFloat3.make(value.gaa, dx.gaa, dy.gaa); } }
    property GradFloat3 brr { get { return GradFloat3.make(value.brr, dx.brr, dy.brr); } }
    property GradFloat3 brg { get { return GradFloat3.make(value.brg, dx.brg, dy.brg); } set { value.brg = newValue.value; dx.brg = newValue.dx; dy.brg = newValue.dy; } }
    property GradFloat3 brb { get { return GradFloat3.make(value.brb, dx.brb, dy.brb); } }
    property GradFloat3 bra { get { return GradFloat3.make(value.bra, dx.bra, dy.bra); } set { value.bra = newValue.value; dx.bra = newValue.dx; dy.bra = newValue.dy; } }
    property GradFloat3 bgr { get { return GradFloat3.make(value.bgr, dx.bgr, dy.bgr); } set { value.bgr = newValue.value; dx.bgr = newValue.dx; dy.bgr = newValue.dy; } }
    property GradFloat3 bgg { get { return GradFloat3.make(value.bgg, dx.bgg, dy.bgg); } }
    property GradFloat3 bgb { get { return GradFloat3.make(value.bgb, dx.bgb, dy.bgb); } }
    property GradFloat3 bga { get { return GradFloat3.make(value.bga, dx.bga, dy.bga); } set { value.bga = newValue.value; dx.bga = newValue.dx; dy.bga = newValue.dy; } }
    property GradFloat3 bbr { get { return GradFloat3.make(value.bbr, dx.bbr, dy.bbr); } }
    property GradFloat3 bbg { get { return GradFloat3.make(value.bbg, dx.bbg, dy.bbg); } }
    property GradFloat3 bbb { get { return GradFloat3.make(value.bbb, dx.bbb, dy.bbb); } }
    property GradFloat3 bba { get { return GradFloat3.make(value.bba, dx.bba, dy.bba); } }
    property GradFloat3 bar { get { return GradFloat3.make(value.bar, dx.bar, dy.bar); } set { value.bar = newValue.value; dx.bar = newValue.dx; dy.bar = newValue.dy; } }
    property GradFloat3 bag { get { return GradFloat3.make(value.bag, dx.bag, dy.bag); } set { value.bag = newValue.value; dx.bag = newValue.dx; dy.bag = newValue.dy; } }
    property GradFloat3 bab { get { return GradFloat3.make(value.bab, dx.bab, dy.bab); } }
    property GradFloat3 baa { get { return GradFloat3.make(value.baa, dx.baa, dy.baa); } }
    property GradFloat3 arr { get { return GradFloat3.make(value.arr, dx.arr, dy.arr); } }
    property GradFloat3 arg { get { return GradFloat3.make(value.arg, dx.arg, dy.arg); } set { value.arg = newValue.value; dx.arg = newValue.dx; dy.arg = newValue.dy; } }
    property GradFloat3 arb { get { return GradFloat3.make(value.arb, dx.arb, dy.arb); } set { value.arb = newValue.value; dx.arb = newValue.dx; dy.arb = newValue.dy; } }
    property GradFloat3 ara { get { return GradFloat3.make(value.ara, dx.ara, dy.ara); } }
    property GradFloat3 agr { get { return GradFloat3.make(value.agr, dx.agr, dy.agr); } set { value.agr = newValue.value; dx.agr = newValue.dx; dy.agr = newValue.dy; } }
    property GradFloat3 agg { get { return GradFloat3.make(value.agg, dx.agg, dy.agg); } }
    property GradFloat3 agb { get { return GradFloat3.make(value.agb, dx.agb, dy.agb); } set { value.agb = newValue.value; dx.agb = newValue.dx; dy.agb = newValue.dy; } }
    property GradFloat3 aga { get { return GradFloat3.make(value.aga, dx.aga, dy.aga); } }
    property GradFloat3 abr { get { return GradFloat3.make(value.abr, dx.abr, dy.abr); } set { value.abr = newValue.value; dx.abr = newValue.dx; dy.abr = newValue.dy; } }
    property GradFloat3 abg { get { return GradFloat3.make(value.abg, dx.abg, dy.abg); } set { value.abg = newValue.value; dx.abg = newValue.dx; dy.abg = newValue.dy; } }
    property GradFloat3 abb { get { return GradFloat3.make(value.abb, dx.abb, dy.abb); } }
    property GradFloat3 aba { get { return GradFloat3.make(value.aba, dx.aba, dy.aba); } }
    property GradFloat3 aar { get { return GradFloat3.make(value.aar, dx.aar, dy.aar); } }
    property GradFloat3 aag { get { return GradFloat3.make(value.aag, dx.aag, dy.aag); } }
    property GradFloat3 aab { get { return GradFloat3.make(value.aab, dx.aab, dy.aab); } }
    property GradFloat3 aaa { get { return GradFloat3.make(value.aaa, dx.aaa, dy.aaa); } }
    property GradFloat4 rrrr { get { return GradFloat4.make(value.rrrr, dx.rrrr, dy.rrrr); } }
    property GradFloat4 rrrg { get { return GradFloat4.make(value.rrrg, dx.rrrg, dy.rrrg); } }
    property GradFloat4 rrrb { get { return GradFloat4.make(value.rrrb, dx.rrrb, dy.rrrb); } }
    property GradFloat4 rrra { get { return GradFloat4.make(value.rrra, dx.rrra, dy.rrra); } }
    property GradFloat4 rrgr { get { return GradFloat4.make(value.rrgr, dx.rrgr, dy.rrgr); } }
    property GradFloat4 rrgg { get { return GradFloat4.make(value.rrgg, dx.rrgg, dy.rrgg); } }
    property GradFloat4 rrgb { get { return GradFloat4.make(value.rrgb, dx.rrgb, dy.rrgb); } }
    property GradFloat4 rrga { get { return GradFloat4.make(value.rrga, dx.rrga, dy.rrga); } }
    property GradFloat4 rrbr { get { return GradFloat4.make(value.rrbr, dx.rrbr, dy.rrbr); } }
    property GradFloat4 rrbg { get { return GradFloat4.make(value.rrbg, dx.rrbg, dy.rrbg); } }
    property GradFloat4 rrbb { get { return GradFloat4.make(value.rrbb, dx.rrbb, dy.rrbb); } }
    property GradFloat4 rrba { get { return GradFloat4.make(value.rrba, dx.rrba, dy.rrba); } }
    property GradFloat4 rrar { get { return GradFloat4.make(value.rrar, dx.rrar, dy.rrar); } }
    property GradFloat4 rrag { get { return GradFloat4.make(value.rrag, dx.rrag, dy.rrag); } }
    property GradFloat4 rrab { get { return GradFloat4.make(value.rrab, dx.rrab, dy.rrab); } }
    property GradFloat4 rraa { get { return GradFloat4.make(value.rraa, dx.rraa, dy.rraa); } }
    property GradFloat4 rgrr { get { return GradFloat4.make(value.rgrr, dx.rgrr, dy.rgrr); } }
    property GradFloat4 rgrg { get { return GradFloat4.make(value.rgrg, dx.rgrg, dy.rgrg); } }
    property GradFloat4 rgrb { get { return GradFloat4.make(value.rgrb, dx.rgrb, dy.rgrb); } }
    property GradFloat4 rgra { get { return GradFloat4.make(value.rgra, dx.rgra, dy.rgra); } }
    property GradFloat4 rggr { get { return GradFloat4.make(value.rggr, dx.rggr, dy.rggr); } }
    property GradFloat4 rggg { get { return GradFloat4.make(value.rggg, dx.rggg, dy.rggg); } }
    property GradFloat4 rggb { get { return GradFloat4.make(value.rggb, dx.rggb, dy.rggb); } }
    property GradFloat4 rgga { get { return GradFloat4.make(value.rgga, dx.rgga, dy.rgga); } }
    property GradFloat4 rgbr { get { return GradFloat4.make(value.rgbr, dx.rgbr, dy.rgbr); } }
    property GradFloat4 rgbg { get { return GradFloat4.make(value.rgbg, dx.rgbg, dy.rgbg); } }
    property GradFloat4 rgbb { get { return GradFloat4.make(value.rgbb, dx.rgbb, dy.rgbb); } }
    property GradFloat4 rgba { get { return GradFloat4.make(value.rgba, dx.rgba, dy.rgba); } set { value.rgba = newValue.value; dx.rgba = newValue.dx; dy.rgba = newValue.dy; } }
    property GradFloat4 rgar { get { return GradFloat4.make(value.rgar, dx.rgar, dy.rgar); } }
    property GradFloat4 rgag { get { return GradFloat4.make(value.rgag, dx.rgag, dy.rgag); } }
    property GradFloat4 rgab { get { return GradFloat4.make(value.rgab, dx.rgab, dy.rgab); } set { value.rgab = newValue.value; dx.rgab = newValue.dx; dy.rgab = newValue.dy; } }
    property GradFloat4 rgaa { get { return GradFloat4.make(value.rgaa, dx.rgaa, dy.rgaa); } }
    property GradFloat4 rbrr { get { return GradFloat4.make(value.rbrr, dx.rbrr, dy.rbrr); } }
    property GradFloat4 rbrg { get { return GradFloat4.make(value.rbrg, dx.rbrg, dy.rbrg); } }
    property GradFloat4 rbrb { get { return GradFloat4.make(value.rbrb, dx.rbrb, dy.rbrb); } }
    property GradFloat4 rbra { get { return GradFloat4.make(value.rbra, dx.rbra, dy.rbra); } }
    property GradFloat4 rbgr { get { return GradFloat4.make(value.rbgr, dx.rbgr, dy.rbgr); } }
    property GradFloat4 rbgg { get { return GradFloat4.make(value.rbgg, dx.rbgg, dy.rbgg); } }
    property GradFloat4 rbgb { get { return GradFloat4.make(value.rbgb, dx.rbgb, dy.rbgb); } }
    property GradFloat4 rbga { get { return GradFloat4.make(value.rbga, dx.rbga, dy.rbga); } set { value.rbga = newValue.value; dx.rbga = newValue.dx; dy.rbga = newValue.dy; } }
    property GradFloat4 rbbr { get { return GradFloat4.make(value.rbbr, dx.rbbr, dy.rbbr); } }
    property GradFloat4 rbbg { get { return GradFloat4.make(value.rbbg, dx.rbbg, dy.rbbg); } }
    property GradFloat4 rbbb { get { return GradFloat4.make(value.rbbb, dx.rbbb, dy.rbbb); } }
    property GradFloat4 rbba { get { return GradFloat4.make(value.rbba, dx.rbba, dy.rbba); } }
    property GradFloat4 rbar { get { return GradFloat4.make(value.rbar, dx.rbar, dy.rbar); } }
    property GradFloat4 rbag { get { return GradFloat4.make(value.rbag, dx.rbag, dy.rbag); } set { value.rbag = newValue.value; dx.rbag = newValue.dx; dy.rbag = newValue.dy; } }
    property GradFloat4 rbab { get { return GradFloat4.make(value.rbab, dx.rbab, dy.rbab); } }
    property GradFloat4 rbaa { get { return GradFloat4.make(value.rbaa, dx.rbaa, dy.rbaa); } }
    property GradFloat4 rarr { get { return GradFloat4.make(value.rarr, dx.rarr, dy.rarr); } }
    property GradFloat4 rarg { get { return GradFloat4.make(value.rarg, dx.rarg, dy.rarg); } }
    property GradFloat4 rarb { get { return GradFloat4.make(value.rarb, dx.rarb, dy.rarb); } }
    property GradFloat4 rara { get { return GradFloat4.make(value.rara, dx.rara, dy.rara); } }
    property GradFloat4 ragr { get { return GradFloat4.make(value.ragr, dx.ragr, dy.ragr); } }
    property GradFloat4 ragg { get { return GradFloat4.make(value.ragg, dx.ragg, dy.ragg); } }
    property GradFloat4 ragb { get { return GradFloat4.make(value.ragb, dx.ragb, dy.ragb); } set { value.ragb = newValue.value; dx.ragb = newValue.dx; dy.ragb = newValue.dy; } }
    property GradFloat4 raga { get { return GradFloat4.make(value.raga, dx.raga, dy.raga); } }
    property GradFloat4 rabr { get { return GradFloat4.make(value.rabr, dx.rabr, dy.rabr); } }
    property GradFloat4 rabg { get { return GradFloat4.make(value.rabg, dx.rabg, dy.rabg); } set { value.rabg = newValue.value; dx.rabg = newValue.dx; dy.rabg = newValue.dy; } }
    property GradFloat4 rabb { get { return GradFloat4.make(value.rabb, dx.rabb, dy.rabb); } }
    property GradFloat4 raba { get { return GradFloat4.make(value.raba, dx.raba, dy.raba); } }
    property GradFloat4 raar { get { return GradFloat4.make(value.raar, dx.raar, dy.raar); } }
    property GradFloat4 raag { get { return GradFloat4.make(value.raag, dx.raag, dy.raag); } }
    property GradFloat4 raab { get { return GradFloat4.make(value.raab, dx.raab, dy.raab); } }
    property GradFloat4 raaa { get { return GradFloat4.make(value.raaa, dx.raaa, dy.raaa); } }
    property GradFloat4 grrr { get { return GradFloat4.make(value.grrr, dx.grrr, dy.grrr); } }
    property GradFloat4 grrg { get { return GradFloat4.make(value.grrg, dx.grrg, dy.grrg); } }
    property GradFloat4 grrb { get { return GradFloat4.make(value.grrb, dx.grrb, dy.grrb); } }
    property GradFloat4 grra { get { return GradFloat4.make(value.grra, dx.grra, dy.grra); } }
    property GradFloat4 grgr { get { return GradFloat4.make(value.grgr, dx.grgr, dy.grgr); } }
    property GradFloat4 grgg { get { return GradFloat4.make(value.grgg, dx.grgg, dy.grgg); } }
    property GradFloat4 grgb { get { return GradFloat4.make(value.grgb, dx.grgb, dy.grgb); } }
    property GradFloat4 grga { get { return GradFloat4.make(value.grga, dx.grga, dy.grga); } }
    property GradFloat4 grbr { get { return GradFloat4.make(value.grbr, dx.grbr, dy.grbr); } }
    property GradFloat4 grbg { get { return GradFloat4.make(value.grbg, dx.grbg, dy.grbg); } }
    property GradFloat4 grbb { get { return GradFloat4.make(value.grbb, dx.grbb, dy.grbb); } }
    property GradFloat4 grba { get { return GradFloat4.make(value.grba, dx.grba, dy.grba); } set { value.grba = newValue.value; dx.grba = newValue.dx; dy.grba = newValue.dy; } }
    property GradFloat4 grar { get { return GradFloat4.make(value.grar, dx.grar, dy.grar); } }
    property GradFloat4 grag { get { return GradFloat4.make(value.grag, dx.grag, dy.grag); } }
    property GradFloat4 grab { get { return GradFloat4.make(value.grab, dx.grab, dy.grab); } set { value.grab = newValue.value; dx.grab = newValue.dx; dy.grab = newValue.dy; } }
    property GradFloat4 graa { get { return GradFloat4.make(value.graa, dx.graa, dy.graa); } }
    property GradFloat4 ggrr { get { return GradFloat4.make(value.ggrr, dx.ggrr, dy.ggrr); } }
    property GradFloat4 ggrg { get { return GradFloat4.make(value.ggrg, dx.ggrg, dy.ggrg); } }
    property GradFloat4 ggrb { get { return GradFloat4.make(value.ggrb, dx.ggrb, dy.ggrb); } }
    property GradFloat4 ggra { get { return GradFloat4.make(value.ggra, dx.ggra, dy.ggra); } }
    property GradFloat4 gggr { get { return GradFloat4.make(value.gggr, dx.gggr, dy.gggr); } }
    property GradFloat4 gggg { get { return GradFloat4.make(value.gggg, dx.gggg, dy.gggg); } }
    property GradFloat4 gggb { get { return GradFloat4.make(value.gggb, dx.gggb, dy.gggb); } }
    property GradFloat4 ggga { get { return GradFloat4.make(value.ggga, dx.ggga, dy.ggga); } }
    property GradFloat4 ggbr { get { return GradFloat4.make(value.ggbr, dx.ggbr, dy.ggbr); } }
    property GradFloat4 ggbg { get { return GradFloat4.make(value.ggbg, dx.ggbg, dy.ggbg); } }
    property GradFloat4 ggbb { get { return GradFloat4.make(value.ggbb, dx.ggbb, dy.ggbb); } }
    property GradFloat4 ggba { get { return GradFloat4.make(value.ggba, dx.ggba, dy.ggba); } }
    property GradFloat4 ggar { get { return GradFloat4.make(value.ggar, dx.ggar, dy.ggar); } }
    property GradFloat4 ggag { get { return GradFloat4.make(value.ggag, dx.ggag, dy.ggag); } }
    property GradFloat4 ggab { get { return GradFloat4.make(value.ggab, dx.ggab, dy.ggab); } }
    property GradFloat4 ggaa { get { return GradFloat4.make(value.ggaa, dx.ggaa, dy.ggaa); } }
    property GradFloat4 gbrr { get { return GradFloat4.make(value.gbrr, dx.gbrr, dy.gbrr); } }
    property GradFloat4 gbrg { get { return GradFloat4.make(value.gbrg, dx.gbrg, dy.gbrg); } }
    property GradFloat4 gbrb { get { return GradFloat4.make(value.gbrb, dx.gbrb, dy.gbrb); } }
    property GradFloat4 gbra { get { return GradFloat4.make(value.gbra, dx.gbra, dy.gbra); } set { value.gbra = newValue.value; dx.gbra = newValue.dx; dy.gbra = newValue.dy; } }
    property GradFloat4 gbgr { get { return GradFloat4.make(value.gbgr, dx.gbgr, dy.gbgr); } }
    property GradFloat4 gbgg { get { return GradFloat4.make(value.gbgg, dx.gbgg, dy.gbgg); } }
    property GradFloat4 gbgb { get { return GradFloat4.make(value.gbgb, dx.gbgb, dy.gbgb); } }
    property GradFloat4 gbga { get { return GradFloat4.make(value.gbga, dx.gbga, dy.gbga); } }
    property GradFloat4 gbbr { get { return GradFloat4.make(value.gbbr, dx.gbbr, dy.gbbr); } }
    property GradFloat4 gbbg { get { return GradFloat4.make(value.gbbg, dx.gbbg, dy.gbbg); } }
    property GradFloat4 gbbb { get { return GradFloat4.make(value.gbbb, dx.gbbb, dy.gbbb); } }
    property GradFloat4 gbba { get { return GradFloat4.make(value.gbba, dx.gbba, dy.gbba); } }
    property GradFloat4 gbar { get { return GradFloat4.make(value.gbar, dx.gbar, dy.gbar); } set { value.gbar = newValue.value; dx.gbar = newValue.dx; dy.gbar = newValue.dy; } }
    property GradFloat4 gbag { get { return GradFloat4.make(value.gbag, dx.gbag, dy.gbag); } }
    property GradFloat4 gbab { get { return GradFloat4.make(value.gbab, dx.gbab, dy.gbab); } }
    property GradFloat4 gbaa { get { return GradFloat4.make(value.gbaa, dx.gbaa, dy.gbaa); } }
    property GradFloat4 garr { get { return GradFloat4.make(value.garr, dx.garr, dy.garr); } }
    property GradFloat4 garg { get { return GradFloat4.make(value.garg, dx.garg, dy.garg); } }
    property GradFloat4 garb { get { return GradFloat4.make(value.garb, dx.garb, dy.garb); } set { value.garb = newValue.value; dx.garb = newValue.dx; dy.garb = newValue.dy; } }
    property GradFloat4 gara { get { return GradFloat4.make(value.gara, dx.gara, dy.gara); } }
    property GradFloat4 gagr { get { return GradFloat4.make(value.gagr, dx.gagr, dy.gagr); } }
    property GradFloat4 gagg { get { return GradFloat4.make(value.gagg, dx.gagg, dy.gagg); } }
    property GradFloat4 gagb { get { return GradFloat4.make(value.gagb, dx.gagb, dy.gagb); } }
    property GradFloat4 gaga { get { return GradFloat4.make(value.gaga, dx.gaga, dy.gaga); } }
    property GradFloat4 gabr { get { return GradFloat4.make(value.gabr, dx.gabr, dy.gabr); } set { value.gabr = newValue.value; dx.gabr = newValue.dx; dy.gabr = newValue.dy; } }
    property GradFloat4 gabg { get { return GradFloat4.make(value.gabg, dx.gabg, dy.gabg); } }
    property GradFloat4 gabb { get { return GradFloat4.make(value.gabb, dx.gabb, dy.gabb); } }
    property GradFloat4 gaba { get { return GradFloat4.make(value.gaba, dx.gaba, dy.gaba); } }
    property GradFloat4 gaar { get { return GradFloat4.make(value.gaar, dx.gaar, dy.gaar); } }
    property GradFloat4 gaag { get { return GradFloat4.make(value.gaag, dx.gaag, dy.gaag); } }
    property GradFloat4 gaab { get { return GradFloat4.make(value.gaab, dx.gaab, dy.gaab); } }
    property GradFloat4 gaaa { get { return GradFloat4.make(value.gaaa, dx.gaaa, dy.gaaa); } }
    property GradFloat4 brrr { get { return GradFloat4.make(value.brrr, dx.brrr, dy.brrr); } }
    property GradFloat4 brrg { get { return GradFloat4.make(value.brrg, dx.brrg, dy.brrg); } }
    property GradFloat4 brrb { get { return GradFloat4.make(value.brrb, dx.brrb, dy.brrb); } }
    property GradFloat4 brra { get { return GradFloat4.make(value.brra, dx.brra, dy.brra); } }
    property GradFloat4 brgr { get { return GradFloat4.make(value.brgr, dx.brgr, dy.brgr); } }
    property GradFloat4 brgg { get { return GradFloat4.make(value.brgg, dx.brgg, dy.brgg); } }
    property GradFloat4 brgb { get { return GradFloat4.make(value.brgb, dx.brgb, dy.brgb); } }
    property GradFloat4 brga { get { return GradFloat4.make(value.brga, dx.brga, dy.brga); } set { value.brga = newValue.value; dx.brga = newValue.dx; dy.brga = newValue.dy; } }
    property GradFloat4 brbr { get { return GradFloat4.make(value.brbr, dx.brbr, dy.brbr); } }
    property GradFloat4 brbg { get { return GradFloat4.make(value.brbg, dx.brbg, dy.brbg); } }
    property GradFloat4 brbb { get { return GradFloat4.make(value.brbb, dx.brbb, dy.brbb); } }
    property GradFloat4 brba { get { return GradFloat4.make(value.brba, dx.brba, dy.brba); } }
    property GradFloat4 brar { get { return GradFloat4.make(value.brar, dx.brar, dy.brar); } }
    property GradFloat4 brag { get { return GradFloat4.make(value.brag, dx.brag, dy.brag); } set { value.brag = newValue.value; dx.brag = newValue.dx; dy.brag = newValue.dy; } }
    property GradFloat4 brab { get { return GradFloat4.make(value.brab, dx.brab, dy.brab); } }
    property GradFloat4 braa { get { return GradFloat4.make(value.braa, dx.braa, dy.braa); } }
    property GradFloat4 bgrr { get { return GradFloat4.make(value.bgrr, dx.bgrr, dy.bgrr); } }
    property GradFloat4 bgrg { get { return GradFloat4.make(value.bgrg, dx.bgrg, dy.bgrg); } }
    property GradFloat4 bgrb { get { return GradFloat4.make(value.bgrb, dx.bgrb, dy.bgrb); } }
    property GradFloat4 bgra { get { return GradFloat4.make(value.bgra, dx.bgra, dy.bgra); } set { value.bgra = newValue.value; dx.bgra = newValue.dx; dy.bgra = newValue.dy; } }
    property GradFloat4 bggr { get { return GradFloat4.make(value.bggr, dx.bggr, dy.bggr); } }
    property GradFloat4 bggg { get { return GradFloat4.make(value.bggg, dx.bggg, dy.bggg); } }
    property GradFloat4 bggb { get { return GradFloat4.make(value.bggb, dx.bggb, dy.bggb); } }
    property GradFloat4 bgga { get { return GradFloat4.make(value.bgga, dx.bgga, dy.bgga); } }
    property GradFloat4 bgbr { get { return GradFloat4.make(value.bgbr, dx.bgbr, dy.bgbr); } }
    property GradFloat4 bgbg { get { return GradFloat4.make(value.bgbg, dx.bgbg, dy.bgbg); } }
    property GradFloat4 bgbb { get { return GradFloat4.make(value.bgbb, dx.bgbb, dy.bgbb); } }
    property GradFloat4 bgba { get { return GradFloat4.make(value.bgba, dx.bgba, dy.bgba); } }
    property GradFloat4 bgar { get { return GradFloat4.make(value.bgar, dx.bgar, dy.bgar); } set { value.bgar = newValue.value; dx.bgar = newValue.dx; dy.bgar = newValue.dy; } }
    property GradFloat4 bgag { get { return GradFloat4.make(value.bgag, dx.bgag, dy.bgag); } }
    property GradFloat4 bgab { get { return GradFloat4.make(value.bgab, dx.bgab, dy.bgab); } }
    property GradFloat4 bgaa { get { return GradFloat4.make(value.bgaa, dx.bgaa, dy.bgaa); } }
    property GradFloat4 bbrr { get { return GradFloat4.make(value.bbrr, dx.bbrr, dy.bbrr); } }
    property GradFloat4 bbrg { get { return GradFloat4.make(value.bbrg, dx.bbrg, dy.bbrg); } }
    property GradFloat4 bbrb { get { return GradFloat4.make(value.bbrb, dx.bbrb, dy.bbrb); } }
    property GradFloat4 bbra { get { return GradFloat4.make(value.bbra, dx.bbra, dy.bbra); } }
    property GradFloat4 bbgr { get { return GradFloat4.make(value.bbgr, dx.bbgr, dy.bbgr); } }
    property GradFloat4 bbgg { get { return GradFloat4.make(value.bbgg, dx.bbgg, dy.bbgg); } }
    property GradFloat4 bbgb { get { return GradFloat4.make(value.bbgb, dx.bbgb, dy.bbgb); } }
    property GradFloat4 bbga { get { return GradFloat4.make(value.bbga, dx.bbga, dy.bbga); } }
    property GradFloat4 bbbr { get { return GradFloat4.make(value.bbbr, dx.bbbr, dy.bbbr); } }
    property GradFloat4 bbbg { get { return GradFloat4.make(value.bbbg, dx.bbbg, dy.bbbg); } }
    property GradFloat4 bbbb { get { return GradFloat4.make(value.bbbb, dx.bbbb, dy.bbbb); } }
    property GradFloat4 bbba { get { return GradFloat4.make(value.bbba, dx.bbba, dy.bbba); } }
    property GradFloat4 bbar { get { return GradFloat4.make(value.bbar, dx.bbar, dy.bbar); } }
    property GradFloat4 bbag { get { return GradFloat4.make(value.bbag, dx.bbag, dy.bbag); } }
    property GradFloat4 bbab { get { return GradFloat4.make(value.bbab, dx.bbab, dy.bbab); } }
    property GradFloat4 bbaa { get { return GradFloat4.make(value.bbaa, dx.bbaa, dy.bbaa); } }
    property GradFloat4 barr { get { return GradFloat4.make(value.barr, dx.barr, dy.barr); } }
    property GradFloat4 barg { get { return GradFloat4.make(value.barg, dx.barg, dy.barg); } set { value.barg = newValue.value; dx.barg = newValue.dx; dy.barg = newValue.dy; } }
    property GradFloat4 barb { get { return GradFloat4.make(value.barb, dx.barb, dy.barb); } }
    property GradFloat4 bara { get { return GradFloat4.make(value.bara, dx.bara, dy.bara); } }
    property GradFloat4 bagr { get { return GradFloat4.make(value.bagr, dx.bagr, dy.bagr); } set { value.bagr = newValue.value; dx.bagr = newValue.dx; dy.bagr = newValue.dy; } }
    property GradFloat4 bagg { get { return GradFloat4.make(value.bagg, dx.bagg, dy.bagg); } }
    property GradFloat4 bagb { get { return GradFloat4.make(value.bagb, dx.bagb, dy.bagb); } }
    property GradFloat4 baga { get { return GradFloat4.make(value.baga, dx.baga, dy.baga); } }
    property GradFloat4 babr { get { return GradFloat4.make(value.babr, dx.babr, dy.babr); } }
    property GradFloat4 babg { get { return GradFloat4.make(value.babg, dx.babg, dy.babg); } }
    property GradFloat4 babb { get { return GradFloat4.make(value.babb, dx.babb, dy.babb); } }
    property GradFloat4 baba { get { return GradFloat4.make(value.baba, dx.baba, dy.baba); } }
    property GradFloat4 baar { get { return GradFloat4.make(value.baar, dx.baar, dy.baar); } }
    property GradFloat4 baag { get { return GradFloat4.make(value.baag, dx.baag, dy.baag); } }
    property GradFloat4 baab { get { return GradFloat4.make(value.baab, dx.baab, dy.baab); } }
    property GradFloat4 baaa { get { return GradFloat4.make(value.baaa, dx.baaa, dy.baaa); } }
    property GradFloat4 arrr { get { return GradFloat4.make(value.arrr, dx.arrr, dy.arrr); } }
    property GradFloat4 arrg { get { return GradFloat4.make(value.arrg, dx.arrg, dy.arrg); } }
    property GradFloat4 arrb { get { return GradFloat4.make(value.arrb, dx.arrb, dy.arrb); } }
    property GradFloat4 arra { get { return GradFloat4.make(value.arra, dx.arra, dy.arra); } }
    property GradFloat4 argr { get { return GradFloat4.make(value.argr, dx.argr, dy.argr); } }
    property GradFloat4 argg { get { return GradFloat4.make(value.argg, dx.argg, dy.argg); } }
    property GradFloat4 argb { get { return GradFloat4.make(value.argb, dx.argb, dy.argb); } set { value.argb = newValue.value; dx.argb = newValue.dx; dy.argb = newValue.dy; } }
    property GradFloat4 arga { get { return GradFloat4.make(value.arga, dx.arga, dy.arga); } }
    property GradFloat4 arbr { get { return GradFloat4.make(value.arbr, dx.arbr, dy.arbr); } }
    property GradFloat4 arbg { get { return GradFloat4.make(value.arbg, dx.arbg, dy.arbg); } set { value.arbg = newValue.value; dx.arbg = newValue.dx; dy.arbg = newValue.dy; } }
    property GradFloat4 arbb { get { return GradFloat4.make(value.arbb, dx.arbb, dy.arbb); } }
    property GradFloat4 arba { get { return GradFloat4.make(value.arba, dx.arba, dy.arba); } }
    property GradFloat4 arar { get { return GradFloat4.make(value.arar, dx.arar, dy.arar); } }
    property GradFloat4 arag { get { return GradFloat4.make(value.arag, dx.arag, dy.arag); } }
    property GradFloat4 arab { get { return GradFloat4.make(value.arab, dx.arab, dy.arab); } }
    property GradFloat4 araa { get { return GradFloat4.make(value.araa, dx.araa, dy.araa); } }
    property GradFloat4 agrr { get { return GradFloat4.make(value.agrr, dx.agrr, dy.agrr); } }
    property GradFloat4 agrg { get { return GradFloat4.make(value.agrg, dx.agrg, dy.agrg); } }
    property GradFloat4 agrb { get { return GradFloat4.make(value.agrb, dx.agrb, dy.agrb); } set { value.agrb = newValue.value; dx.agrb = newValue.dx; dy.agrb = newValue.dy; } }
    property GradFloat4 agra { get { return GradFloat4.make(value.agra, dx.agra, dy.agra); } }
    property GradFloat4 aggr { get { return GradFloat4.make(value.aggr, dx.aggr, dy.aggr); } }
    property GradFloat4 aggg { get { return GradFloat4.make(value.aggg, dx.aggg, dy.aggg); } }
    property GradFloat4 aggb { get { return GradFloat4.make(value.aggb, dx.aggb, dy.aggb); } }
    property GradFloat4 agga { get { return GradFloat4.make(value.agga, dx.agga, dy.agga); } }
    property GradFloat4 agbr { get { return GradFloat4.make(value.agbr, dx.agbr, dy.agbr); } set { value.agbr = newValue.value; dx.agbr = newValue.dx; dy.agbr = newValue.dy; } }
    property GradFloat4 agbg { get { return GradFloat4.make(value.agbg, dx.agbg, dy.agbg); } }
    property GradFloat4 agbb { get { return GradFloat4.make(value.agbb, dx.agbb, dy.agbb); } }
    property GradFloat4 agba { get { return GradFloat4.make(value.agba, dx.agba, dy.agba); } }
    property GradFloat4 agar { get { return GradFloat4.make(value.agar, dx.agar, dy.agar); } }
    property GradFloat4 agag { get { return GradFloat4.make(value.agag, dx.agag, dy.agag); } }
    property GradFloat4 agab { get { return GradFloat4.make(value.agab, dx.agab, dy.agab); } }
    property GradFloat4 agaa { get { return GradFloat4.make(value.agaa, dx.agaa, dy.agaa); } }
    property GradFloat4 abrr { get { return GradFloat4.make(value.abrr, dx.abrr, dy.abrr); } }
    property GradFloat4 abrg { get { return GradFloat4.make(value.abrg, dx.abrg, dy.abrg); } set { value.abrg = newValue.value; dx.abrg = newValue.dx; dy.abrg = newValue.dy; } }
    property GradFloat4 abrb { get { return GradFloat4.make(value.abrb, dx.abrb, dy.abrb); } }
    property GradFloat4 abra { get { return GradFloat4.make(value.abra, dx.abra, dy.abra); } }
    property GradFloat4 abgr { get { return GradFloat4.make(value.abgr, dx.abgr, dy.abgr); } set { value.abgr = newValue.value; dx.abgr = newValue.dx; dy.abgr = newValue.dy; } }
    property GradFloat4 abgg { get { return GradFloat4.make(value.abgg, dx.abgg, dy.abgg); } }
    property GradFloat4 abgb { get { return GradFloat4.make(value.abgb, dx.abgb, dy.abgb); } }
    property GradFloat4 abga { get { return GradFloat4.make(value.abga, dx.abga, dy.abga); } }
    property GradFloat4 abbr { get { return GradFloat4.make(value.abbr, dx.abbr, dy.abbr); } }
    property GradFloat4 abbg { get { return GradFloat4.make(value.abbg, dx.abbg, dy.abbg); } }
    property GradFloat4 abbb { get { return GradFloat4.make(value.abbb, dx.abbb, dy.abbb); } }
    property GradFloat4 abba { get { return GradFloat4.make(value.abba, dx.abba, dy.abba); } }
    property GradFloat4 abar { get { return GradFloat4.make(value.abar, dx.abar, dy.abar); } }
    property GradFloat4 abag { get { return GradFloat4.make(value.abag, dx.abag, dy.abag); } }
    property GradFloat4 abab { get { return GradFloat4.make(value.abab, dx.abab, dy.abab); } }
    property GradFloat4 abaa { get { return GradFloat4.make(value.abaa, dx.abaa, dy.abaa); } }
    property GradFloat4 aarr { get { return GradFloat4.make(value.aarr, dx.aarr, dy.aarr); } }
    property GradFloat4 aarg { get { return GradFloat4.make(value.aarg, dx.aarg, dy.aarg); } }
    property GradFloat4 aarb { get { return GradFloat4.make(value.aarb, dx.aarb, dy.aarb); } }
    property GradFloat4 aara { get { return GradFloat4.make(value.aara, dx.aara, dy.aara); } }
    property GradFloat4 aagr { get { return GradFloat4.make(value.aagr, dx.aagr, dy.aagr); } }
    property GradFloat4 aagg { get { return GradFloat4.make(value.aagg, dx.aagg, dy.aagg); } }
    property GradFloat4 aagb { get { return GradFloat4.make(value.aagb, dx.aagb, dy.aagb); } }
    property GradFloat4 aaga { get { return GradFloat4.make(value.aaga, dx.aaga, dy.aaga); } }
    property GradFloat4 aabr { get { return GradFloat4.make(value.aabr, dx.aabr, dy.aabr); } }
    property GradFloat4 aabg { get { return GradFloat4.make(value.aabg, dx.aabg, dy.aabg); } }
    property GradFloat4 aabb { get { return GradFloat4.make(value.aabb, dx.aabb, dy.aabb); } }
    property GradFloat4 aaba { get { return GradFloat4.make(value.aaba, dx.aaba, dy.aaba); } }
    property GradFloat4 aaar { get { return GradFloat4.make(value.aaar, dx.aaar, dy.aaar); } }
    property GradFloat4 aaag { get { return GradFloat4.make(value.aaag, dx.aaag, dy.aaag); } }
    property GradFloat4 aaab { get { return GradFloat4.make(value.aaab, dx.aaab, dy.aaab); } }
    property GradFloat4 aaaa { get { return GradFloat4.make(value.aaaa, dx.aaaa, dy.aaaa); } }
};

GradFloat operator+(GradFloat a, GradFloat b) { return GradFloat.make(a.value + b.value, a.dx + b.dx, a.dy + b.dy); }
GradFloat operator-(GradFloat a, GradFloat b) { return GradFloat.make(a.value - b.value, a.dx - b.dx, a.dy - b.dy); }
GradFloat operator*(GradFloat a, GradFloat b)
{
    return GradFloat.make(a.value * b.value, a.dx * b.value + a.value * b.dx, a.dy * b.value + a.value * b.dy);
}
GradFloat operator/(GradFloat a, GradFloat b)
{
    float q = a.value / b.value;
    float inv = 1.0 / b.value;
    return GradFloat.make(q, (a.dx - q * b.dx) * inv, (a.dy - q * b.dy) * inv);
}
GradFloat operator/(float a, GradFloat b) { return GradFloat(a) / b; }
GradFloat operator/(GradFloat a, float b) { return a / GradFloat(b); }
GradFloat operator%(GradFloat a, GradFloat b)
{
    float q = trunc(a.value / b.value);
    return GradFloat.make(fmod(a.value, b.value), a.dx - b.dx * q, a.dy - b.dy * q);
}
__prefix GradFloat operator-(GradFloat a) { return GradFloat.make(-a.value, -a.dx, -a.dy); }
__prefix GradFloat operator+(GradFloat a) { return a; }
GradFloat operator+=(in out GradFloat a, GradFloat b) { a = a + b; return a; }
GradFloat operator-=(in out GradFloat a, GradFloat b) { a = a - b; return a; }
GradFloat operator*=(in out GradFloat a, GradFloat b) { a = a * b; return a; }
GradFloat operator/=(in out GradFloat a, GradFloat b) { a = a / b; return a; }
GradFloat operator%=(in out GradFloat a, GradFloat b) { a = a % b; return a; }
bool operator<(GradFloat a, GradFloat b) { return a.value < b.value; }
bool operator>(GradFloat a, GradFloat b) { return a.value > b.value; }
bool operator<=(GradFloat a, GradFloat b) { return a.value <= b.value; }
bool operator>=(GradFloat a, GradFloat b) { return a.value >= b.value; }
bool operator==(GradFloat a, GradFloat b) { return a.value == b.value; }
bool operator!=(GradFloat a, GradFloat b) { return a.value != b.value; }
__prefix GradFloat operator++(in out GradFloat a) { a = a + 1.0; return a; }
__postfix GradFloat operator++(in out GradFloat a) { GradFloat old = a; a = a + 1.0; return old; }
__prefix GradFloat operator--(in out GradFloat a) { a = a - 1.0; return a; }
__postfix GradFloat operator--(in out GradFloat a) { GradFloat old = a; a = a - 1.0; return old; }

GradFloat2 operator+(GradFloat2 a, GradFloat2 b) { return GradFloat2.make(a.value + b.value, a.dx + b.dx, a.dy + b.dy); }
GradFloat2 operator-(GradFloat2 a, GradFloat2 b) { return GradFloat2.make(a.value - b.value, a.dx - b.dx, a.dy - b.dy); }
GradFloat2 operator*(GradFloat2 a, GradFloat2 b)
{
    return GradFloat2.make(a.value * b.value, a.dx * b.value + a.value * b.dx, a.dy * b.value + a.value * b.dy);
}
GradFloat2 operator/(GradFloat2 a, GradFloat2 b)
{
    float2 q = a.value / b.value;
    float2 inv = 1.0 / b.value;
    return GradFloat2.make(q, (a.dx - q * b.dx) * inv, (a.dy - q * b.dy) * inv);
}
GradFloat2 operator%(GradFloat2 a, GradFloat2 b)
{
    float2 q = trunc(a.value / b.value);
    return GradFloat2.make(fmod(a.value, b.value), a.dx - b.dx * q, a.dy - b.dy * q);
}
__prefix GradFloat2 operator-(GradFloat2 a) { return GradFloat2.make(-a.value, -a.dx, -a.dy); }
__prefix GradFloat2 operator+(GradFloat2 a) { return a; }
GradFloat2 operator+=(in out GradFloat2 a, GradFloat2 b) { a = a + b; return a; }
GradFloat2 operator-=(in out GradFloat2 a, GradFloat2 b) { a = a - b; return a; }
GradFloat2 operator*=(in out GradFloat2 a, GradFloat2 b) { a = a * b; return a; }
GradFloat2 operator/=(in out GradFloat2 a, GradFloat2 b) { a = a / b; return a; }
GradFloat2 operator%=(in out GradFloat2 a, GradFloat2 b) { a = a % b; return a; }
bool2 operator<(GradFloat2 a, GradFloat2 b) { return a.value < b.value; }
bool2 operator>(GradFloat2 a, GradFloat2 b) { return a.value > b.value; }
bool2 operator<=(GradFloat2 a, GradFloat2 b) { return a.value <= b.value; }
bool2 operator>=(GradFloat2 a, GradFloat2 b) { return a.value >= b.value; }
bool2 operator==(GradFloat2 a, GradFloat2 b) { return a.value == b.value; }
bool2 operator!=(GradFloat2 a, GradFloat2 b) { return a.value != b.value; }

GradFloat3 operator+(GradFloat3 a, GradFloat3 b) { return GradFloat3.make(a.value + b.value, a.dx + b.dx, a.dy + b.dy); }
GradFloat3 operator-(GradFloat3 a, GradFloat3 b) { return GradFloat3.make(a.value - b.value, a.dx - b.dx, a.dy - b.dy); }
GradFloat3 operator*(GradFloat3 a, GradFloat3 b)
{
    return GradFloat3.make(a.value * b.value, a.dx * b.value + a.value * b.dx, a.dy * b.value + a.value * b.dy);
}
GradFloat3 operator/(GradFloat3 a, GradFloat3 b)
{
    float3 q = a.value / b.value;
    float3 inv = 1.0 / b.value;
    return GradFloat3.make(q, (a.dx - q * b.dx) * inv, (a.dy - q * b.dy) * inv);
}
GradFloat3 operator%(GradFloat3 a, GradFloat3 b)
{
    float3 q = trunc(a.value / b.value);
    return GradFloat3.make(fmod(a.value, b.value), a.dx - b.dx * q, a.dy - b.dy * q);
}
__prefix GradFloat3 operator-(GradFloat3 a) { return GradFloat3.make(-a.value, -a.dx, -a.dy); }
__prefix GradFloat3 operator+(GradFloat3 a) { return a; }
GradFloat3 operator+=(in out GradFloat3 a, GradFloat3 b) { a = a + b; return a; }
GradFloat3 operator-=(in out GradFloat3 a, GradFloat3 b) { a = a - b; return a; }
GradFloat3 operator*=(in out GradFloat3 a, GradFloat3 b) { a = a * b; return a; }
GradFloat3 operator/=(in out GradFloat3 a, GradFloat3 b) { a = a / b; return a; }
GradFloat3 operator%=(in out GradFloat3 a, GradFloat3 b) { a = a % b; return a; }
bool3 operator<(GradFloat3 a, GradFloat3 b) { return a.value < b.value; }
bool3 operator>(GradFloat3 a, GradFloat3 b) { return a.value > b.value; }
bool3 operator<=(GradFloat3 a, GradFloat3 b) { return a.value <= b.value; }
bool3 operator>=(GradFloat3 a, GradFloat3 b) { return a.value >= b.value; }
bool3 operator==(GradFloat3 a, GradFloat3 b) { return a.value == b.value; }
bool3 operator!=(GradFloat3 a, GradFloat3 b) { return a.value != b.value; }

GradFloat4 operator+(GradFloat4 a, GradFloat4 b) { return GradFloat4.make(a.value + b.value, a.dx + b.dx, a.dy + b.dy); }
GradFloat4 operator-(GradFloat4 a, GradFloat4 b) { return GradFloat4.make(a.value - b.value, a.dx - b.dx, a.dy - b.dy); }
GradFloat4 operator*(GradFloat4 a, GradFloat4 b)
{
    return GradFloat4.make(a.value * b.value, a.dx * b.value + a.value * b.dx, a.dy * b.value + a.value * b.dy);
}
GradFloat4 operator/(GradFloat4 a, GradFloat4 b)
{
    float4 q = a.value / b.value;
    float4 inv = 1.0 / b.value;
    return GradFloat4.make(q, (a.dx - q * b.dx) * inv, (a.dy - q * b.dy) * inv);
}
GradFloat4 operator%(GradFloat4 a, GradFloat4 b)
{
    float4 q = trunc(a.value / b.value);
    return GradFloat4.make(fmod(a.value, b.value), a.dx - b.dx * q, a.dy - b.dy * q);
}
__prefix GradFloat4 operator-(GradFloat4 a) { return GradFloat4.make(-a.value, -a.dx, -a.dy); }
__prefix GradFloat4 operator+(GradFloat4 a) { return a; }
GradFloat4 operator+=(in out GradFloat4 a, GradFloat4 b) { a = a + b; return a; }
GradFloat4 operator-=(in out GradFloat4 a, GradFloat4 b) { a = a - b; return a; }
GradFloat4 operator*=(in out GradFloat4 a, GradFloat4 b) { a = a * b; return a; }
GradFloat4 operator/=(in out GradFloat4 a, GradFloat4 b) { a = a / b; return a; }
GradFloat4 operator%=(in out GradFloat4 a, GradFloat4 b) { a = a % b; return a; }
bool4 operator<(GradFloat4 a, GradFloat4 b) { return a.value < b.value; }
bool4 operator>(GradFloat4 a, GradFloat4 b) { return a.value > b.value; }
bool4 operator<=(GradFloat4 a, GradFloat4 b) { return a.value <= b.value; }
bool4 operator>=(GradFloat4 a, GradFloat4 b) { return a.value >= b.value; }
bool4 operator==(GradFloat4 a, GradFloat4 b) { return a.value == b.value; }
bool4 operator!=(GradFloat4 a, GradFloat4 b) { return a.value != b.value; }

GradFloat sqrt(GradFloat a)
{
    float x = a.value;
    float r = sqrt(x);
    float f = float(select(r > float(0.0), 0.5 / r, float(0.0)));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat rsqrt(GradFloat a)
{
    float x = a.value;
    float r = rsqrt(x);
    float f = float(select(x > float(0.0), -0.5 * r / x, float(0.0)));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat rcp(GradFloat a)
{
    float x = a.value;
    float r = rcp(x);
    float f = float(select(x != float(0.0), -r * r, float(0.0)));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat sin(GradFloat a)
{
    float x = a.value;
    float r = sin(x);
    float f = float(cos(x));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat cos(GradFloat a)
{
    float x = a.value;
    float r = cos(x);
    float f = float(-sin(x));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat tan(GradFloat a)
{
    float x = a.value;
    float r = tan(x);
    float f = float(float(1.0) + r * r);
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat asin(GradFloat a)
{
    float x = a.value;
    float r = asin(x);
    float f = float(select(abs(x) < float(1.0), rsqrt(float(1.0) - x * x), float(0.0)));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat acos(GradFloat a)
{
    float x = a.value;
    float r = acos(x);
    float f = float(select(abs(x) < float(1.0), -rsqrt(float(1.0) - x * x), float(0.0)));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat atan(GradFloat a)
{
    float x = a.value;
    float r = atan(x);
    float f = float(float(1.0) / (float(1.0) + x * x));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat sinh(GradFloat a)
{
    float x = a.value;
    float r = sinh(x);
    float f = float(cosh(x));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat cosh(GradFloat a)
{
    float x = a.value;
    float r = cosh(x);
    float f = float(sinh(x));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat tanh(GradFloat a)
{
    float x = a.value;
    float r = tanh(x);
    float f = float(float(1.0) - r * r);
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat exp(GradFloat a)
{
    float x = a.value;
    float r = exp(x);
    float f = float(r);
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat exp2(GradFloat a)
{
    float x = a.value;
    float r = exp2(x);
    float f = float(r * 0.6931471805599453);
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat log(GradFloat a)
{
    float x = a.value;
    float r = log(x);
    float f = float(select(x > float(0.0), float(1.0) / x, float(0.0)));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat log2(GradFloat a)
{
    float x = a.value;
    float r = log2(x);
    float f = float(select(x > float(0.0), 1.4426950408889634 / x, float(0.0)));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat log10(GradFloat a)
{
    float x = a.value;
    float r = log10(x);
    float f = float(select(x > float(0.0), 0.4342944819032518 / x, float(0.0)));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat abs(GradFloat a)
{
    float x = a.value;
    float r = abs(x);
    float f = float(float(sign(x)));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat saturate(GradFloat a)
{
    float x = a.value;
    float r = saturate(x);
    float f = float(step(float(0.0), x) * step(x, float(1.0)));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat floor(GradFloat a)
{
    float x = a.value;
    float r = floor(x);
    float f = float(float(0.0));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat ceil(GradFloat a)
{
    float x = a.value;
    float r = ceil(x);
    float f = float(float(0.0));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat round(GradFloat a)
{
    float x = a.value;
    float r = round(x);
    float f = float(float(0.0));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat trunc(GradFloat a)
{
    float x = a.value;
    float r = trunc(x);
    float f = float(float(0.0));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat frac(GradFloat a)
{
    float x = a.value;
    float r = frac(x);
    float f = float(float(1.0));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat sign(GradFloat a)
{
    float x = a.value;
    float r = float(sign(x));
    float f = float(float(0.0));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat radians(GradFloat a)
{
    float x = a.value;
    float r = radians(x);
    float f = float(float(0.017453292519943295));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat degrees(GradFloat a)
{
    float x = a.value;
    float r = degrees(x);
    float f = float(float(57.29577951308232));
    return GradFloat.make(r, a.dx * f, a.dy * f);
}
GradFloat pow(GradFloat a, GradFloat b)
{
    float r = pow(a.value, b.value);
    float fa = select(a.value > float(0.0), b.value * pow(a.value, b.value - float(1.0)), float(0.0));
    float fb = select(a.value > float(0.0), r * log(a.value), float(0.0));
    return GradFloat.make(r, a.dx * fa + b.dx * fb, a.dy * fa + b.dy * fb);
}
GradFloat atan2(GradFloat y, GradFloat x)
{
    float den = x.value * x.value + y.value * y.value;
    float fy = select(den > float(0.0), x.value / den, float(0.0));
    float fx = select(den > float(0.0), -y.value / den, float(0.0));
    return GradFloat.make(atan2(y.value, x.value), y.dx * fy + x.dx * fx, y.dy * fy + x.dy * fx);
}
GradFloat fmod(GradFloat a, GradFloat b) { return a % b; }
GradFloat min(GradFloat a, GradFloat b)
{
    bool pickA = a.value <= b.value;
    return GradFloat.make(min(a.value, b.value), select(pickA, a.dx, b.dx), select(pickA, a.dy, b.dy));
}
GradFloat max(GradFloat a, GradFloat b)
{
    bool pickA = a.value >= b.value;
    return GradFloat.make(max(a.value, b.value), select(pickA, a.dx, b.dx), select(pickA, a.dy, b.dy));
}
GradFloat step(GradFloat edge, GradFloat x) { return GradFloat.make(step(edge.value, x.value), float(0.0), float(0.0)); }
GradFloat lerp(GradFloat a, GradFloat b, GradFloat s) { return a + (b - a) * s; }
GradFloat mad(GradFloat a, GradFloat b, GradFloat c) { return a * b + c; }
GradFloat clamp(GradFloat x, GradFloat lo, GradFloat hi) { return min(max(x, lo), hi); }
GradFloat smoothstep(GradFloat lo, GradFloat hi, GradFloat x)
{
    GradFloat s = saturate((x - lo) / (hi - lo));
    return s * s * (3.0 - 2.0 * s);
}
GradFloat dot(GradFloat a, GradFloat b)
{
    return GradFloat.make(
        dot(a.value, b.value),
        dot(a.dx, b.value) + dot(a.value, b.dx),
        dot(a.dy, b.value) + dot(a.value, b.dy));
}
GradFloat length(GradFloat a)
{
    float s = float(sign(a.value));
    return GradFloat.make(abs(a.value), a.dx * s, a.dy * s);
}
GradFloat distance(GradFloat a, GradFloat b) { return length(a - b); }
void sincos(GradFloat a, out GradFloat s, out GradFloat c) { s = sin(a); c = cos(a); }
GradFloat ddx(GradFloat a) { return GradFloat.make(a.dx, float(0.0), float(0.0)); }
GradFloat ddy(GradFloat a) { return GradFloat.make(a.dy, float(0.0), float(0.0)); }
GradFloat ddx_fine(GradFloat a) { return ddx(a); }
GradFloat ddy_fine(GradFloat a) { return ddy(a); }
GradFloat ddx_coarse(GradFloat a) { return ddx(a); }
GradFloat ddy_coarse(GradFloat a) { return ddy(a); }
GradFloat fwidth(GradFloat a) { return GradFloat.make(abs(a.dx) + abs(a.dy), float(0.0), float(0.0)); }
bool isnan(GradFloat a) { return isnan(a.value); }
bool isinf(GradFloat a) { return isinf(a.value); }
bool isfinite(GradFloat a) { return isfinite(a.value); }
uint asuint(GradFloat a) { return asuint(a.value); }
int asint(GradFloat a) { return asint(a.value); }
GradFloat select(bool c, GradFloat a, GradFloat b) { return c ? a : b; }

GradFloat2 sqrt(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = sqrt(x);
    float2 f = float2(select(r > float2(0.0), 0.5 / r, float2(0.0)));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 rsqrt(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = rsqrt(x);
    float2 f = float2(select(x > float2(0.0), -0.5 * r / x, float2(0.0)));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 rcp(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = rcp(x);
    float2 f = float2(select(x != float2(0.0), -r * r, float2(0.0)));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 sin(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = sin(x);
    float2 f = float2(cos(x));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 cos(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = cos(x);
    float2 f = float2(-sin(x));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 tan(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = tan(x);
    float2 f = float2(float2(1.0) + r * r);
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 asin(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = asin(x);
    float2 f = float2(select(abs(x) < float2(1.0), rsqrt(float2(1.0) - x * x), float2(0.0)));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 acos(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = acos(x);
    float2 f = float2(select(abs(x) < float2(1.0), -rsqrt(float2(1.0) - x * x), float2(0.0)));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 atan(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = atan(x);
    float2 f = float2(float2(1.0) / (float2(1.0) + x * x));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 sinh(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = sinh(x);
    float2 f = float2(cosh(x));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 cosh(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = cosh(x);
    float2 f = float2(sinh(x));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 tanh(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = tanh(x);
    float2 f = float2(float2(1.0) - r * r);
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 exp(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = exp(x);
    float2 f = float2(r);
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 exp2(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = exp2(x);
    float2 f = float2(r * 0.6931471805599453);
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 log(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = log(x);
    float2 f = float2(select(x > float2(0.0), float2(1.0) / x, float2(0.0)));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 log2(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = log2(x);
    float2 f = float2(select(x > float2(0.0), 1.4426950408889634 / x, float2(0.0)));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 log10(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = log10(x);
    float2 f = float2(select(x > float2(0.0), 0.4342944819032518 / x, float2(0.0)));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 abs(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = abs(x);
    float2 f = float2(float2(sign(x)));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 saturate(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = saturate(x);
    float2 f = float2(step(float2(0.0), x) * step(x, float2(1.0)));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 floor(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = floor(x);
    float2 f = float2(float2(0.0));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 ceil(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = ceil(x);
    float2 f = float2(float2(0.0));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 round(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = round(x);
    float2 f = float2(float2(0.0));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 trunc(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = trunc(x);
    float2 f = float2(float2(0.0));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 frac(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = frac(x);
    float2 f = float2(float2(1.0));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 sign(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = float2(sign(x));
    float2 f = float2(float2(0.0));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 radians(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = radians(x);
    float2 f = float2(float2(0.017453292519943295));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 degrees(GradFloat2 a)
{
    float2 x = a.value;
    float2 r = degrees(x);
    float2 f = float2(float2(57.29577951308232));
    return GradFloat2.make(r, a.dx * f, a.dy * f);
}
GradFloat2 pow(GradFloat2 a, GradFloat2 b)
{
    float2 r = pow(a.value, b.value);
    float2 fa = select(a.value > float2(0.0), b.value * pow(a.value, b.value - float2(1.0)), float2(0.0));
    float2 fb = select(a.value > float2(0.0), r * log(a.value), float2(0.0));
    return GradFloat2.make(r, a.dx * fa + b.dx * fb, a.dy * fa + b.dy * fb);
}
GradFloat2 atan2(GradFloat2 y, GradFloat2 x)
{
    float2 den = x.value * x.value + y.value * y.value;
    float2 fy = select(den > float2(0.0), x.value / den, float2(0.0));
    float2 fx = select(den > float2(0.0), -y.value / den, float2(0.0));
    return GradFloat2.make(atan2(y.value, x.value), y.dx * fy + x.dx * fx, y.dy * fy + x.dy * fx);
}
GradFloat2 fmod(GradFloat2 a, GradFloat2 b) { return a % b; }
GradFloat2 min(GradFloat2 a, GradFloat2 b)
{
    bool2 pickA = a.value <= b.value;
    return GradFloat2.make(min(a.value, b.value), select(pickA, a.dx, b.dx), select(pickA, a.dy, b.dy));
}
GradFloat2 max(GradFloat2 a, GradFloat2 b)
{
    bool2 pickA = a.value >= b.value;
    return GradFloat2.make(max(a.value, b.value), select(pickA, a.dx, b.dx), select(pickA, a.dy, b.dy));
}
GradFloat2 step(GradFloat2 edge, GradFloat2 x) { return GradFloat2.make(step(edge.value, x.value), float2(0.0), float2(0.0)); }
GradFloat2 lerp(GradFloat2 a, GradFloat2 b, GradFloat2 s) { return a + (b - a) * s; }
GradFloat2 mad(GradFloat2 a, GradFloat2 b, GradFloat2 c) { return a * b + c; }
GradFloat2 clamp(GradFloat2 x, GradFloat2 lo, GradFloat2 hi) { return min(max(x, lo), hi); }
GradFloat2 smoothstep(GradFloat2 lo, GradFloat2 hi, GradFloat2 x)
{
    GradFloat2 s = saturate((x - lo) / (hi - lo));
    return s * s * (3.0 - 2.0 * s);
}
GradFloat dot(GradFloat2 a, GradFloat2 b)
{
    return GradFloat.make(
        dot(a.value, b.value),
        dot(a.dx, b.value) + dot(a.value, b.dx),
        dot(a.dy, b.value) + dot(a.value, b.dy));
}
GradFloat length(GradFloat2 a)
{
    float r = length(a.value);
    float inv = r > 0.0 ? 1.0 / r : 0.0;
    return GradFloat.make(r, dot(a.value, a.dx) * inv, dot(a.value, a.dy) * inv);
}
GradFloat distance(GradFloat2 a, GradFloat2 b) { return length(a - b); }
GradFloat2 normalize(GradFloat2 a)
{
    float2 n = normalize(a.value);
    float len = length(a.value);
    float inv = len > 0.0 ? 1.0 / len : 0.0;
    bool valid = len > 0.0;
    float2 dx = select(valid, (a.dx - n * dot(n, a.dx)) * inv, float2(0.0));
    float2 dy = select(valid, (a.dy - n * dot(n, a.dy)) * inv, float2(0.0));
    return GradFloat2.make(n, dx, dy);
}
GradFloat2 reflect(GradFloat2 i, GradFloat2 n) { return i - 2.0 * dot(n, i) * n; }
void sincos(GradFloat2 a, out GradFloat2 s, out GradFloat2 c) { s = sin(a); c = cos(a); }
GradFloat2 ddx(GradFloat2 a) { return GradFloat2.make(a.dx, float2(0.0), float2(0.0)); }
GradFloat2 ddy(GradFloat2 a) { return GradFloat2.make(a.dy, float2(0.0), float2(0.0)); }
GradFloat2 ddx_fine(GradFloat2 a) { return ddx(a); }
GradFloat2 ddy_fine(GradFloat2 a) { return ddy(a); }
GradFloat2 ddx_coarse(GradFloat2 a) { return ddx(a); }
GradFloat2 ddy_coarse(GradFloat2 a) { return ddy(a); }
GradFloat2 fwidth(GradFloat2 a) { return GradFloat2.make(abs(a.dx) + abs(a.dy), float2(0.0), float2(0.0)); }
bool2 isnan(GradFloat2 a) { return isnan(a.value); }
bool2 isinf(GradFloat2 a) { return isinf(a.value); }
bool2 isfinite(GradFloat2 a) { return isfinite(a.value); }
uint2 asuint(GradFloat2 a) { return asuint(a.value); }
int2 asint(GradFloat2 a) { return asint(a.value); }
GradFloat2 select(bool c, GradFloat2 a, GradFloat2 b) { return c ? a : b; }
GradFloat2 select(bool2 c, GradFloat2 a, GradFloat2 b)
{
    return GradFloat2.make(select(c, a.value, b.value), select(c, a.dx, b.dx), select(c, a.dy, b.dy));
}

GradFloat3 sqrt(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = sqrt(x);
    float3 f = float3(select(r > float3(0.0), 0.5 / r, float3(0.0)));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 rsqrt(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = rsqrt(x);
    float3 f = float3(select(x > float3(0.0), -0.5 * r / x, float3(0.0)));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 rcp(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = rcp(x);
    float3 f = float3(select(x != float3(0.0), -r * r, float3(0.0)));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 sin(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = sin(x);
    float3 f = float3(cos(x));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 cos(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = cos(x);
    float3 f = float3(-sin(x));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 tan(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = tan(x);
    float3 f = float3(float3(1.0) + r * r);
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 asin(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = asin(x);
    float3 f = float3(select(abs(x) < float3(1.0), rsqrt(float3(1.0) - x * x), float3(0.0)));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 acos(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = acos(x);
    float3 f = float3(select(abs(x) < float3(1.0), -rsqrt(float3(1.0) - x * x), float3(0.0)));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 atan(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = atan(x);
    float3 f = float3(float3(1.0) / (float3(1.0) + x * x));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 sinh(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = sinh(x);
    float3 f = float3(cosh(x));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 cosh(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = cosh(x);
    float3 f = float3(sinh(x));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 tanh(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = tanh(x);
    float3 f = float3(float3(1.0) - r * r);
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 exp(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = exp(x);
    float3 f = float3(r);
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 exp2(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = exp2(x);
    float3 f = float3(r * 0.6931471805599453);
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 log(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = log(x);
    float3 f = float3(select(x > float3(0.0), float3(1.0) / x, float3(0.0)));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 log2(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = log2(x);
    float3 f = float3(select(x > float3(0.0), 1.4426950408889634 / x, float3(0.0)));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 log10(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = log10(x);
    float3 f = float3(select(x > float3(0.0), 0.4342944819032518 / x, float3(0.0)));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 abs(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = abs(x);
    float3 f = float3(float3(sign(x)));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 saturate(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = saturate(x);
    float3 f = float3(step(float3(0.0), x) * step(x, float3(1.0)));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 floor(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = floor(x);
    float3 f = float3(float3(0.0));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 ceil(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = ceil(x);
    float3 f = float3(float3(0.0));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 round(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = round(x);
    float3 f = float3(float3(0.0));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 trunc(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = trunc(x);
    float3 f = float3(float3(0.0));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 frac(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = frac(x);
    float3 f = float3(float3(1.0));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 sign(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = float3(sign(x));
    float3 f = float3(float3(0.0));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 radians(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = radians(x);
    float3 f = float3(float3(0.017453292519943295));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 degrees(GradFloat3 a)
{
    float3 x = a.value;
    float3 r = degrees(x);
    float3 f = float3(float3(57.29577951308232));
    return GradFloat3.make(r, a.dx * f, a.dy * f);
}
GradFloat3 pow(GradFloat3 a, GradFloat3 b)
{
    float3 r = pow(a.value, b.value);
    float3 fa = select(a.value > float3(0.0), b.value * pow(a.value, b.value - float3(1.0)), float3(0.0));
    float3 fb = select(a.value > float3(0.0), r * log(a.value), float3(0.0));
    return GradFloat3.make(r, a.dx * fa + b.dx * fb, a.dy * fa + b.dy * fb);
}
GradFloat3 atan2(GradFloat3 y, GradFloat3 x)
{
    float3 den = x.value * x.value + y.value * y.value;
    float3 fy = select(den > float3(0.0), x.value / den, float3(0.0));
    float3 fx = select(den > float3(0.0), -y.value / den, float3(0.0));
    return GradFloat3.make(atan2(y.value, x.value), y.dx * fy + x.dx * fx, y.dy * fy + x.dy * fx);
}
GradFloat3 fmod(GradFloat3 a, GradFloat3 b) { return a % b; }
GradFloat3 min(GradFloat3 a, GradFloat3 b)
{
    bool3 pickA = a.value <= b.value;
    return GradFloat3.make(min(a.value, b.value), select(pickA, a.dx, b.dx), select(pickA, a.dy, b.dy));
}
GradFloat3 max(GradFloat3 a, GradFloat3 b)
{
    bool3 pickA = a.value >= b.value;
    return GradFloat3.make(max(a.value, b.value), select(pickA, a.dx, b.dx), select(pickA, a.dy, b.dy));
}
GradFloat3 step(GradFloat3 edge, GradFloat3 x) { return GradFloat3.make(step(edge.value, x.value), float3(0.0), float3(0.0)); }
GradFloat3 lerp(GradFloat3 a, GradFloat3 b, GradFloat3 s) { return a + (b - a) * s; }
GradFloat3 mad(GradFloat3 a, GradFloat3 b, GradFloat3 c) { return a * b + c; }
GradFloat3 clamp(GradFloat3 x, GradFloat3 lo, GradFloat3 hi) { return min(max(x, lo), hi); }
GradFloat3 smoothstep(GradFloat3 lo, GradFloat3 hi, GradFloat3 x)
{
    GradFloat3 s = saturate((x - lo) / (hi - lo));
    return s * s * (3.0 - 2.0 * s);
}
GradFloat dot(GradFloat3 a, GradFloat3 b)
{
    return GradFloat.make(
        dot(a.value, b.value),
        dot(a.dx, b.value) + dot(a.value, b.dx),
        dot(a.dy, b.value) + dot(a.value, b.dy));
}
GradFloat length(GradFloat3 a)
{
    float r = length(a.value);
    float inv = r > 0.0 ? 1.0 / r : 0.0;
    return GradFloat.make(r, dot(a.value, a.dx) * inv, dot(a.value, a.dy) * inv);
}
GradFloat distance(GradFloat3 a, GradFloat3 b) { return length(a - b); }
GradFloat3 normalize(GradFloat3 a)
{
    float3 n = normalize(a.value);
    float len = length(a.value);
    float inv = len > 0.0 ? 1.0 / len : 0.0;
    bool valid = len > 0.0;
    float3 dx = select(valid, (a.dx - n * dot(n, a.dx)) * inv, float3(0.0));
    float3 dy = select(valid, (a.dy - n * dot(n, a.dy)) * inv, float3(0.0));
    return GradFloat3.make(n, dx, dy);
}
GradFloat3 reflect(GradFloat3 i, GradFloat3 n) { return i - 2.0 * dot(n, i) * n; }
void sincos(GradFloat3 a, out GradFloat3 s, out GradFloat3 c) { s = sin(a); c = cos(a); }
GradFloat3 ddx(GradFloat3 a) { return GradFloat3.make(a.dx, float3(0.0), float3(0.0)); }
GradFloat3 ddy(GradFloat3 a) { return GradFloat3.make(a.dy, float3(0.0), float3(0.0)); }
GradFloat3 ddx_fine(GradFloat3 a) { return ddx(a); }
GradFloat3 ddy_fine(GradFloat3 a) { return ddy(a); }
GradFloat3 ddx_coarse(GradFloat3 a) { return ddx(a); }
GradFloat3 ddy_coarse(GradFloat3 a) { return ddy(a); }
GradFloat3 fwidth(GradFloat3 a) { return GradFloat3.make(abs(a.dx) + abs(a.dy), float3(0.0), float3(0.0)); }
bool3 isnan(GradFloat3 a) { return isnan(a.value); }
bool3 isinf(GradFloat3 a) { return isinf(a.value); }
bool3 isfinite(GradFloat3 a) { return isfinite(a.value); }
uint3 asuint(GradFloat3 a) { return asuint(a.value); }
int3 asint(GradFloat3 a) { return asint(a.value); }
GradFloat3 select(bool c, GradFloat3 a, GradFloat3 b) { return c ? a : b; }
GradFloat3 select(bool3 c, GradFloat3 a, GradFloat3 b)
{
    return GradFloat3.make(select(c, a.value, b.value), select(c, a.dx, b.dx), select(c, a.dy, b.dy));
}

GradFloat4 sqrt(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = sqrt(x);
    float4 f = float4(select(r > float4(0.0), 0.5 / r, float4(0.0)));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 rsqrt(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = rsqrt(x);
    float4 f = float4(select(x > float4(0.0), -0.5 * r / x, float4(0.0)));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 rcp(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = rcp(x);
    float4 f = float4(select(x != float4(0.0), -r * r, float4(0.0)));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 sin(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = sin(x);
    float4 f = float4(cos(x));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 cos(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = cos(x);
    float4 f = float4(-sin(x));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 tan(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = tan(x);
    float4 f = float4(float4(1.0) + r * r);
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 asin(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = asin(x);
    float4 f = float4(select(abs(x) < float4(1.0), rsqrt(float4(1.0) - x * x), float4(0.0)));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 acos(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = acos(x);
    float4 f = float4(select(abs(x) < float4(1.0), -rsqrt(float4(1.0) - x * x), float4(0.0)));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 atan(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = atan(x);
    float4 f = float4(float4(1.0) / (float4(1.0) + x * x));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 sinh(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = sinh(x);
    float4 f = float4(cosh(x));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 cosh(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = cosh(x);
    float4 f = float4(sinh(x));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 tanh(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = tanh(x);
    float4 f = float4(float4(1.0) - r * r);
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 exp(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = exp(x);
    float4 f = float4(r);
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 exp2(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = exp2(x);
    float4 f = float4(r * 0.6931471805599453);
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 log(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = log(x);
    float4 f = float4(select(x > float4(0.0), float4(1.0) / x, float4(0.0)));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 log2(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = log2(x);
    float4 f = float4(select(x > float4(0.0), 1.4426950408889634 / x, float4(0.0)));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 log10(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = log10(x);
    float4 f = float4(select(x > float4(0.0), 0.4342944819032518 / x, float4(0.0)));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 abs(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = abs(x);
    float4 f = float4(float4(sign(x)));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 saturate(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = saturate(x);
    float4 f = float4(step(float4(0.0), x) * step(x, float4(1.0)));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 floor(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = floor(x);
    float4 f = float4(float4(0.0));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 ceil(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = ceil(x);
    float4 f = float4(float4(0.0));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 round(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = round(x);
    float4 f = float4(float4(0.0));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 trunc(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = trunc(x);
    float4 f = float4(float4(0.0));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 frac(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = frac(x);
    float4 f = float4(float4(1.0));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 sign(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = float4(sign(x));
    float4 f = float4(float4(0.0));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 radians(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = radians(x);
    float4 f = float4(float4(0.017453292519943295));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 degrees(GradFloat4 a)
{
    float4 x = a.value;
    float4 r = degrees(x);
    float4 f = float4(float4(57.29577951308232));
    return GradFloat4.make(r, a.dx * f, a.dy * f);
}
GradFloat4 pow(GradFloat4 a, GradFloat4 b)
{
    float4 r = pow(a.value, b.value);
    float4 fa = select(a.value > float4(0.0), b.value * pow(a.value, b.value - float4(1.0)), float4(0.0));
    float4 fb = select(a.value > float4(0.0), r * log(a.value), float4(0.0));
    return GradFloat4.make(r, a.dx * fa + b.dx * fb, a.dy * fa + b.dy * fb);
}
GradFloat4 atan2(GradFloat4 y, GradFloat4 x)
{
    float4 den = x.value * x.value + y.value * y.value;
    float4 fy = select(den > float4(0.0), x.value / den, float4(0.0));
    float4 fx = select(den > float4(0.0), -y.value / den, float4(0.0));
    return GradFloat4.make(atan2(y.value, x.value), y.dx * fy + x.dx * fx, y.dy * fy + x.dy * fx);
}
GradFloat4 fmod(GradFloat4 a, GradFloat4 b) { return a % b; }
GradFloat4 min(GradFloat4 a, GradFloat4 b)
{
    bool4 pickA = a.value <= b.value;
    return GradFloat4.make(min(a.value, b.value), select(pickA, a.dx, b.dx), select(pickA, a.dy, b.dy));
}
GradFloat4 max(GradFloat4 a, GradFloat4 b)
{
    bool4 pickA = a.value >= b.value;
    return GradFloat4.make(max(a.value, b.value), select(pickA, a.dx, b.dx), select(pickA, a.dy, b.dy));
}
GradFloat4 step(GradFloat4 edge, GradFloat4 x) { return GradFloat4.make(step(edge.value, x.value), float4(0.0), float4(0.0)); }
GradFloat4 lerp(GradFloat4 a, GradFloat4 b, GradFloat4 s) { return a + (b - a) * s; }
GradFloat4 mad(GradFloat4 a, GradFloat4 b, GradFloat4 c) { return a * b + c; }
GradFloat4 clamp(GradFloat4 x, GradFloat4 lo, GradFloat4 hi) { return min(max(x, lo), hi); }
GradFloat4 smoothstep(GradFloat4 lo, GradFloat4 hi, GradFloat4 x)
{
    GradFloat4 s = saturate((x - lo) / (hi - lo));
    return s * s * (3.0 - 2.0 * s);
}
GradFloat dot(GradFloat4 a, GradFloat4 b)
{
    return GradFloat.make(
        dot(a.value, b.value),
        dot(a.dx, b.value) + dot(a.value, b.dx),
        dot(a.dy, b.value) + dot(a.value, b.dy));
}
GradFloat length(GradFloat4 a)
{
    float r = length(a.value);
    float inv = r > 0.0 ? 1.0 / r : 0.0;
    return GradFloat.make(r, dot(a.value, a.dx) * inv, dot(a.value, a.dy) * inv);
}
GradFloat distance(GradFloat4 a, GradFloat4 b) { return length(a - b); }
GradFloat4 normalize(GradFloat4 a)
{
    float4 n = normalize(a.value);
    float len = length(a.value);
    float inv = len > 0.0 ? 1.0 / len : 0.0;
    bool valid = len > 0.0;
    float4 dx = select(valid, (a.dx - n * dot(n, a.dx)) * inv, float4(0.0));
    float4 dy = select(valid, (a.dy - n * dot(n, a.dy)) * inv, float4(0.0));
    return GradFloat4.make(n, dx, dy);
}
GradFloat4 reflect(GradFloat4 i, GradFloat4 n) { return i - 2.0 * dot(n, i) * n; }
void sincos(GradFloat4 a, out GradFloat4 s, out GradFloat4 c) { s = sin(a); c = cos(a); }
GradFloat4 ddx(GradFloat4 a) { return GradFloat4.make(a.dx, float4(0.0), float4(0.0)); }
GradFloat4 ddy(GradFloat4 a) { return GradFloat4.make(a.dy, float4(0.0), float4(0.0)); }
GradFloat4 ddx_fine(GradFloat4 a) { return ddx(a); }
GradFloat4 ddy_fine(GradFloat4 a) { return ddy(a); }
GradFloat4 ddx_coarse(GradFloat4 a) { return ddx(a); }
GradFloat4 ddy_coarse(GradFloat4 a) { return ddy(a); }
GradFloat4 fwidth(GradFloat4 a) { return GradFloat4.make(abs(a.dx) + abs(a.dy), float4(0.0), float4(0.0)); }
bool4 isnan(GradFloat4 a) { return isnan(a.value); }
bool4 isinf(GradFloat4 a) { return isinf(a.value); }
bool4 isfinite(GradFloat4 a) { return isfinite(a.value); }
uint4 asuint(GradFloat4 a) { return asuint(a.value); }
int4 asint(GradFloat4 a) { return asint(a.value); }
GradFloat4 select(bool c, GradFloat4 a, GradFloat4 b) { return c ? a : b; }
GradFloat4 select(bool4 c, GradFloat4 a, GradFloat4 b)
{
    return GradFloat4.make(select(c, a.value, b.value), select(c, a.dx, b.dx), select(c, a.dy, b.dy));
}

GradFloat3 cross(GradFloat3 a, GradFloat3 b)
{
    return GradFloat3.make(
        cross(a.value, b.value),
        cross(a.dx, b.value) + cross(a.value, b.dx),
        cross(a.dy, b.value) + cross(a.value, b.dy));
}

struct GradFloat2x2
{
    GradFloat2 r0;
    GradFloat2 r1;

    __init() { r0 = GradFloat2(); r1 = GradFloat2(); }
    __init(GradFloat2 a0, GradFloat2 a1)
    {
        r0 = a0;
        r1 = a1;
    }
    __init(GradFloat s00, GradFloat s01, GradFloat s10, GradFloat s11)
    {
        r0 = GradFloat2(s00, s01);
        r1 = GradFloat2(s10, s11);
    }
    __implicit_conversion __init(float2x2 x)
    {
        r0 = GradFloat2(x[0]);
        r1 = GradFloat2(x[1]);
    }
    __implicit_conversion __init(float x) { GradFloat2 row = GradFloat2(x); r0 = row; r1 = row; }
    __implicit_conversion __init(int x) { GradFloat2 row = GradFloat2(float(x)); r0 = row; r1 = row; }
    __implicit_conversion __init(uint x) { GradFloat2 row = GradFloat2(float(x)); r0 = row; r1 = row; }
    __init(GradFloat2x3 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
    }
    __init(GradFloat2x4 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
    }
    __init(GradFloat3x2 x)
    {
        r0 = x.r0;
        r1 = x.r1;
    }
    __init(GradFloat3x3 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
    }
    __init(GradFloat3x4 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
    }
    __init(GradFloat4x2 x)
    {
        r0 = x.r0;
        r1 = x.r1;
    }
    __init(GradFloat4x3 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
    }
    __init(GradFloat4x4 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
    }
    __subscript(int i) -> GradFloat2
    {
        get { return (i == 0 ? r0 : r1); }
        set
        {
            if (i == 0) r0 = newValue;
            else r1 = newValue;
        }
    }
};
GradFloat2x2 operator+(GradFloat2x2 a, GradFloat2x2 b)
{
    return GradFloat2x2(a.r0 + b.r0, a.r1 + b.r1);
}
GradFloat2x2 operator-(GradFloat2x2 a, GradFloat2x2 b)
{
    return GradFloat2x2(a.r0 - b.r0, a.r1 - b.r1);
}
GradFloat2x2 operator*(GradFloat2x2 a, GradFloat2x2 b)
{
    return GradFloat2x2(a.r0 * b.r0, a.r1 * b.r1);
}
GradFloat2x2 operator/(GradFloat2x2 a, GradFloat2x2 b)
{
    return GradFloat2x2(a.r0 / b.r0, a.r1 / b.r1);
}
__prefix GradFloat2x2 operator-(GradFloat2x2 a) { return GradFloat2x2(-a.r0, -a.r1); }

struct GradFloat2x3
{
    GradFloat3 r0;
    GradFloat3 r1;

    __init() { r0 = GradFloat3(); r1 = GradFloat3(); }
    __init(GradFloat3 a0, GradFloat3 a1)
    {
        r0 = a0;
        r1 = a1;
    }
    __init(GradFloat s00, GradFloat s01, GradFloat s02, GradFloat s10, GradFloat s11, GradFloat s12)
    {
        r0 = GradFloat3(s00, s01, s02);
        r1 = GradFloat3(s10, s11, s12);
    }
    __implicit_conversion __init(float2x3 x)
    {
        r0 = GradFloat3(x[0]);
        r1 = GradFloat3(x[1]);
    }
    __implicit_conversion __init(float x) { GradFloat3 row = GradFloat3(x); r0 = row; r1 = row; }
    __implicit_conversion __init(int x) { GradFloat3 row = GradFloat3(float(x)); r0 = row; r1 = row; }
    __implicit_conversion __init(uint x) { GradFloat3 row = GradFloat3(float(x)); r0 = row; r1 = row; }
    __init(GradFloat2x4 x)
    {
        r0 = GradFloat3(x.r0);
        r1 = GradFloat3(x.r1);
    }
    __init(GradFloat3x3 x)
    {
        r0 = x.r0;
        r1 = x.r1;
    }
    __init(GradFloat3x4 x)
    {
        r0 = GradFloat3(x.r0);
        r1 = GradFloat3(x.r1);
    }
    __init(GradFloat4x3 x)
    {
        r0 = x.r0;
        r1 = x.r1;
    }
    __init(GradFloat4x4 x)
    {
        r0 = GradFloat3(x.r0);
        r1 = GradFloat3(x.r1);
    }
    __subscript(int i) -> GradFloat3
    {
        get { return (i == 0 ? r0 : r1); }
        set
        {
            if (i == 0) r0 = newValue;
            else r1 = newValue;
        }
    }
};
GradFloat2x3 operator+(GradFloat2x3 a, GradFloat2x3 b)
{
    return GradFloat2x3(a.r0 + b.r0, a.r1 + b.r1);
}
GradFloat2x3 operator-(GradFloat2x3 a, GradFloat2x3 b)
{
    return GradFloat2x3(a.r0 - b.r0, a.r1 - b.r1);
}
GradFloat2x3 operator*(GradFloat2x3 a, GradFloat2x3 b)
{
    return GradFloat2x3(a.r0 * b.r0, a.r1 * b.r1);
}
GradFloat2x3 operator/(GradFloat2x3 a, GradFloat2x3 b)
{
    return GradFloat2x3(a.r0 / b.r0, a.r1 / b.r1);
}
__prefix GradFloat2x3 operator-(GradFloat2x3 a) { return GradFloat2x3(-a.r0, -a.r1); }

struct GradFloat2x4
{
    GradFloat4 r0;
    GradFloat4 r1;

    __init() { r0 = GradFloat4(); r1 = GradFloat4(); }
    __init(GradFloat4 a0, GradFloat4 a1)
    {
        r0 = a0;
        r1 = a1;
    }
    __init(GradFloat s00, GradFloat s01, GradFloat s02, GradFloat s03, GradFloat s10, GradFloat s11, GradFloat s12, GradFloat s13)
    {
        r0 = GradFloat4(s00, s01, s02, s03);
        r1 = GradFloat4(s10, s11, s12, s13);
    }
    __implicit_conversion __init(float2x4 x)
    {
        r0 = GradFloat4(x[0]);
        r1 = GradFloat4(x[1]);
    }
    __implicit_conversion __init(float x) { GradFloat4 row = GradFloat4(x); r0 = row; r1 = row; }
    __implicit_conversion __init(int x) { GradFloat4 row = GradFloat4(float(x)); r0 = row; r1 = row; }
    __implicit_conversion __init(uint x) { GradFloat4 row = GradFloat4(float(x)); r0 = row; r1 = row; }
    __init(GradFloat3x4 x)
    {
        r0 = x.r0;
        r1 = x.r1;
    }
    __init(GradFloat4x4 x)
    {
        r0 = x.r0;
        r1 = x.r1;
    }
    __subscript(int i) -> GradFloat4
    {
        get { return (i == 0 ? r0 : r1); }
        set
        {
            if (i == 0) r0 = newValue;
            else r1 = newValue;
        }
    }
};
GradFloat2x4 operator+(GradFloat2x4 a, GradFloat2x4 b)
{
    return GradFloat2x4(a.r0 + b.r0, a.r1 + b.r1);
}
GradFloat2x4 operator-(GradFloat2x4 a, GradFloat2x4 b)
{
    return GradFloat2x4(a.r0 - b.r0, a.r1 - b.r1);
}
GradFloat2x4 operator*(GradFloat2x4 a, GradFloat2x4 b)
{
    return GradFloat2x4(a.r0 * b.r0, a.r1 * b.r1);
}
GradFloat2x4 operator/(GradFloat2x4 a, GradFloat2x4 b)
{
    return GradFloat2x4(a.r0 / b.r0, a.r1 / b.r1);
}
__prefix GradFloat2x4 operator-(GradFloat2x4 a) { return GradFloat2x4(-a.r0, -a.r1); }

struct GradFloat3x2
{
    GradFloat2 r0;
    GradFloat2 r1;
    GradFloat2 r2;

    __init() { r0 = GradFloat2(); r1 = GradFloat2(); r2 = GradFloat2(); }
    __init(GradFloat2 a0, GradFloat2 a1, GradFloat2 a2)
    {
        r0 = a0;
        r1 = a1;
        r2 = a2;
    }
    __init(GradFloat s00, GradFloat s01, GradFloat s10, GradFloat s11, GradFloat s20, GradFloat s21)
    {
        r0 = GradFloat2(s00, s01);
        r1 = GradFloat2(s10, s11);
        r2 = GradFloat2(s20, s21);
    }
    __implicit_conversion __init(float3x2 x)
    {
        r0 = GradFloat2(x[0]);
        r1 = GradFloat2(x[1]);
        r2 = GradFloat2(x[2]);
    }
    __implicit_conversion __init(float x) { GradFloat2 row = GradFloat2(x); r0 = row; r1 = row; r2 = row; }
    __implicit_conversion __init(int x) { GradFloat2 row = GradFloat2(float(x)); r0 = row; r1 = row; r2 = row; }
    __implicit_conversion __init(uint x) { GradFloat2 row = GradFloat2(float(x)); r0 = row; r1 = row; r2 = row; }
    __init(GradFloat3x3 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
        r2 = GradFloat2(x.r2);
    }
    __init(GradFloat3x4 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
        r2 = GradFloat2(x.r2);
    }
    __init(GradFloat4x2 x)
    {
        r0 = x.r0;
        r1 = x.r1;
        r2 = x.r2;
    }
    __init(GradFloat4x3 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
        r2 = GradFloat2(x.r2);
    }
    __init(GradFloat4x4 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
        r2 = GradFloat2(x.r2);
    }
    __subscript(int i) -> GradFloat2
    {
        get { return (i == 0 ? r0 : (i == 1 ? r1 : r2)); }
        set
        {
            if (i == 0) r0 = newValue;
            else if (i == 1) r1 = newValue;
            else r2 = newValue;
        }
    }
};
GradFloat3x2 operator+(GradFloat3x2 a, GradFloat3x2 b)
{
    return GradFloat3x2(a.r0 + b.r0, a.r1 + b.r1, a.r2 + b.r2);
}
GradFloat3x2 operator-(GradFloat3x2 a, GradFloat3x2 b)
{
    return GradFloat3x2(a.r0 - b.r0, a.r1 - b.r1, a.r2 - b.r2);
}
GradFloat3x2 operator*(GradFloat3x2 a, GradFloat3x2 b)
{
    return GradFloat3x2(a.r0 * b.r0, a.r1 * b.r1, a.r2 * b.r2);
}
GradFloat3x2 operator/(GradFloat3x2 a, GradFloat3x2 b)
{
    return GradFloat3x2(a.r0 / b.r0, a.r1 / b.r1, a.r2 / b.r2);
}
__prefix GradFloat3x2 operator-(GradFloat3x2 a) { return GradFloat3x2(-a.r0, -a.r1, -a.r2); }

struct GradFloat3x3
{
    GradFloat3 r0;
    GradFloat3 r1;
    GradFloat3 r2;

    __init() { r0 = GradFloat3(); r1 = GradFloat3(); r2 = GradFloat3(); }
    __init(GradFloat3 a0, GradFloat3 a1, GradFloat3 a2)
    {
        r0 = a0;
        r1 = a1;
        r2 = a2;
    }
    __init(GradFloat s00, GradFloat s01, GradFloat s02, GradFloat s10, GradFloat s11, GradFloat s12, GradFloat s20, GradFloat s21, GradFloat s22)
    {
        r0 = GradFloat3(s00, s01, s02);
        r1 = GradFloat3(s10, s11, s12);
        r2 = GradFloat3(s20, s21, s22);
    }
    __implicit_conversion __init(float3x3 x)
    {
        r0 = GradFloat3(x[0]);
        r1 = GradFloat3(x[1]);
        r2 = GradFloat3(x[2]);
    }
    __implicit_conversion __init(float x) { GradFloat3 row = GradFloat3(x); r0 = row; r1 = row; r2 = row; }
    __implicit_conversion __init(int x) { GradFloat3 row = GradFloat3(float(x)); r0 = row; r1 = row; r2 = row; }
    __implicit_conversion __init(uint x) { GradFloat3 row = GradFloat3(float(x)); r0 = row; r1 = row; r2 = row; }
    __init(GradFloat3x4 x)
    {
        r0 = GradFloat3(x.r0);
        r1 = GradFloat3(x.r1);
        r2 = GradFloat3(x.r2);
    }
    __init(GradFloat4x3 x)
    {
        r0 = x.r0;
        r1 = x.r1;
        r2 = x.r2;
    }
    __init(GradFloat4x4 x)
    {
        r0 = GradFloat3(x.r0);
        r1 = GradFloat3(x.r1);
        r2 = GradFloat3(x.r2);
    }
    __subscript(int i) -> GradFloat3
    {
        get { return (i == 0 ? r0 : (i == 1 ? r1 : r2)); }
        set
        {
            if (i == 0) r0 = newValue;
            else if (i == 1) r1 = newValue;
            else r2 = newValue;
        }
    }
};
GradFloat3x3 operator+(GradFloat3x3 a, GradFloat3x3 b)
{
    return GradFloat3x3(a.r0 + b.r0, a.r1 + b.r1, a.r2 + b.r2);
}
GradFloat3x3 operator-(GradFloat3x3 a, GradFloat3x3 b)
{
    return GradFloat3x3(a.r0 - b.r0, a.r1 - b.r1, a.r2 - b.r2);
}
GradFloat3x3 operator*(GradFloat3x3 a, GradFloat3x3 b)
{
    return GradFloat3x3(a.r0 * b.r0, a.r1 * b.r1, a.r2 * b.r2);
}
GradFloat3x3 operator/(GradFloat3x3 a, GradFloat3x3 b)
{
    return GradFloat3x3(a.r0 / b.r0, a.r1 / b.r1, a.r2 / b.r2);
}
GradFloat3x3 operator/(GradFloat3x3 a, GradFloat b)
{
    return GradFloat3x3(a.r0 / b, a.r1 / b, a.r2 / b);
}
__prefix GradFloat3x3 operator-(GradFloat3x3 a) { return GradFloat3x3(-a.r0, -a.r1, -a.r2); }

struct GradFloat3x4
{
    GradFloat4 r0;
    GradFloat4 r1;
    GradFloat4 r2;

    __init() { r0 = GradFloat4(); r1 = GradFloat4(); r2 = GradFloat4(); }
    __init(GradFloat4 a0, GradFloat4 a1, GradFloat4 a2)
    {
        r0 = a0;
        r1 = a1;
        r2 = a2;
    }
    __init(GradFloat s00, GradFloat s01, GradFloat s02, GradFloat s03, GradFloat s10, GradFloat s11, GradFloat s12, GradFloat s13, GradFloat s20, GradFloat s21, GradFloat s22, GradFloat s23)
    {
        r0 = GradFloat4(s00, s01, s02, s03);
        r1 = GradFloat4(s10, s11, s12, s13);
        r2 = GradFloat4(s20, s21, s22, s23);
    }
    __implicit_conversion __init(float3x4 x)
    {
        r0 = GradFloat4(x[0]);
        r1 = GradFloat4(x[1]);
        r2 = GradFloat4(x[2]);
    }
    __implicit_conversion __init(float x) { GradFloat4 row = GradFloat4(x); r0 = row; r1 = row; r2 = row; }
    __implicit_conversion __init(int x) { GradFloat4 row = GradFloat4(float(x)); r0 = row; r1 = row; r2 = row; }
    __implicit_conversion __init(uint x) { GradFloat4 row = GradFloat4(float(x)); r0 = row; r1 = row; r2 = row; }
    __init(GradFloat4x4 x)
    {
        r0 = x.r0;
        r1 = x.r1;
        r2 = x.r2;
    }
    __subscript(int i) -> GradFloat4
    {
        get { return (i == 0 ? r0 : (i == 1 ? r1 : r2)); }
        set
        {
            if (i == 0) r0 = newValue;
            else if (i == 1) r1 = newValue;
            else r2 = newValue;
        }
    }
};
GradFloat3x4 operator+(GradFloat3x4 a, GradFloat3x4 b)
{
    return GradFloat3x4(a.r0 + b.r0, a.r1 + b.r1, a.r2 + b.r2);
}
GradFloat3x4 operator-(GradFloat3x4 a, GradFloat3x4 b)
{
    return GradFloat3x4(a.r0 - b.r0, a.r1 - b.r1, a.r2 - b.r2);
}
GradFloat3x4 operator*(GradFloat3x4 a, GradFloat3x4 b)
{
    return GradFloat3x4(a.r0 * b.r0, a.r1 * b.r1, a.r2 * b.r2);
}
GradFloat3x4 operator/(GradFloat3x4 a, GradFloat3x4 b)
{
    return GradFloat3x4(a.r0 / b.r0, a.r1 / b.r1, a.r2 / b.r2);
}
__prefix GradFloat3x4 operator-(GradFloat3x4 a) { return GradFloat3x4(-a.r0, -a.r1, -a.r2); }

struct GradFloat4x2
{
    GradFloat2 r0;
    GradFloat2 r1;
    GradFloat2 r2;
    GradFloat2 r3;

    __init() { r0 = GradFloat2(); r1 = GradFloat2(); r2 = GradFloat2(); r3 = GradFloat2(); }
    __init(GradFloat2 a0, GradFloat2 a1, GradFloat2 a2, GradFloat2 a3)
    {
        r0 = a0;
        r1 = a1;
        r2 = a2;
        r3 = a3;
    }
    __init(GradFloat s00, GradFloat s01, GradFloat s10, GradFloat s11, GradFloat s20, GradFloat s21, GradFloat s30, GradFloat s31)
    {
        r0 = GradFloat2(s00, s01);
        r1 = GradFloat2(s10, s11);
        r2 = GradFloat2(s20, s21);
        r3 = GradFloat2(s30, s31);
    }
    __implicit_conversion __init(float4x2 x)
    {
        r0 = GradFloat2(x[0]);
        r1 = GradFloat2(x[1]);
        r2 = GradFloat2(x[2]);
        r3 = GradFloat2(x[3]);
    }
    __implicit_conversion __init(float x) { GradFloat2 row = GradFloat2(x); r0 = row; r1 = row; r2 = row; r3 = row; }
    __implicit_conversion __init(int x) { GradFloat2 row = GradFloat2(float(x)); r0 = row; r1 = row; r2 = row; r3 = row; }
    __implicit_conversion __init(uint x) { GradFloat2 row = GradFloat2(float(x)); r0 = row; r1 = row; r2 = row; r3 = row; }
    __init(GradFloat4x3 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
        r2 = GradFloat2(x.r2);
        r3 = GradFloat2(x.r3);
    }
    __init(GradFloat4x4 x)
    {
        r0 = GradFloat2(x.r0);
        r1 = GradFloat2(x.r1);
        r2 = GradFloat2(x.r2);
        r3 = GradFloat2(x.r3);
    }
    __subscript(int i) -> GradFloat2
    {
        get { return (i == 0 ? r0 : (i == 1 ? r1 : (i == 2 ? r2 : r3))); }
        set
        {
            if (i == 0) r0 = newValue;
            else if (i == 1) r1 = newValue;
            else if (i == 2) r2 = newValue;
            else r3 = newValue;
        }
    }
};
GradFloat4x2 operator+(GradFloat4x2 a, GradFloat4x2 b)
{
    return GradFloat4x2(a.r0 + b.r0, a.r1 + b.r1, a.r2 + b.r2, a.r3 + b.r3);
}
GradFloat4x2 operator-(GradFloat4x2 a, GradFloat4x2 b)
{
    return GradFloat4x2(a.r0 - b.r0, a.r1 - b.r1, a.r2 - b.r2, a.r3 - b.r3);
}
GradFloat4x2 operator*(GradFloat4x2 a, GradFloat4x2 b)
{
    return GradFloat4x2(a.r0 * b.r0, a.r1 * b.r1, a.r2 * b.r2, a.r3 * b.r3);
}
GradFloat4x2 operator/(GradFloat4x2 a, GradFloat4x2 b)
{
    return GradFloat4x2(a.r0 / b.r0, a.r1 / b.r1, a.r2 / b.r2, a.r3 / b.r3);
}
__prefix GradFloat4x2 operator-(GradFloat4x2 a) { return GradFloat4x2(-a.r0, -a.r1, -a.r2, -a.r3); }

struct GradFloat4x3
{
    GradFloat3 r0;
    GradFloat3 r1;
    GradFloat3 r2;
    GradFloat3 r3;

    __init() { r0 = GradFloat3(); r1 = GradFloat3(); r2 = GradFloat3(); r3 = GradFloat3(); }
    __init(GradFloat3 a0, GradFloat3 a1, GradFloat3 a2, GradFloat3 a3)
    {
        r0 = a0;
        r1 = a1;
        r2 = a2;
        r3 = a3;
    }
    __init(GradFloat s00, GradFloat s01, GradFloat s02, GradFloat s10, GradFloat s11, GradFloat s12, GradFloat s20, GradFloat s21, GradFloat s22, GradFloat s30, GradFloat s31, GradFloat s32)
    {
        r0 = GradFloat3(s00, s01, s02);
        r1 = GradFloat3(s10, s11, s12);
        r2 = GradFloat3(s20, s21, s22);
        r3 = GradFloat3(s30, s31, s32);
    }
    __implicit_conversion __init(float4x3 x)
    {
        r0 = GradFloat3(x[0]);
        r1 = GradFloat3(x[1]);
        r2 = GradFloat3(x[2]);
        r3 = GradFloat3(x[3]);
    }
    __implicit_conversion __init(float x) { GradFloat3 row = GradFloat3(x); r0 = row; r1 = row; r2 = row; r3 = row; }
    __implicit_conversion __init(int x) { GradFloat3 row = GradFloat3(float(x)); r0 = row; r1 = row; r2 = row; r3 = row; }
    __implicit_conversion __init(uint x) { GradFloat3 row = GradFloat3(float(x)); r0 = row; r1 = row; r2 = row; r3 = row; }
    __init(GradFloat4x4 x)
    {
        r0 = GradFloat3(x.r0);
        r1 = GradFloat3(x.r1);
        r2 = GradFloat3(x.r2);
        r3 = GradFloat3(x.r3);
    }
    __subscript(int i) -> GradFloat3
    {
        get { return (i == 0 ? r0 : (i == 1 ? r1 : (i == 2 ? r2 : r3))); }
        set
        {
            if (i == 0) r0 = newValue;
            else if (i == 1) r1 = newValue;
            else if (i == 2) r2 = newValue;
            else r3 = newValue;
        }
    }
};
GradFloat4x3 operator+(GradFloat4x3 a, GradFloat4x3 b)
{
    return GradFloat4x3(a.r0 + b.r0, a.r1 + b.r1, a.r2 + b.r2, a.r3 + b.r3);
}
GradFloat4x3 operator-(GradFloat4x3 a, GradFloat4x3 b)
{
    return GradFloat4x3(a.r0 - b.r0, a.r1 - b.r1, a.r2 - b.r2, a.r3 - b.r3);
}
GradFloat4x3 operator*(GradFloat4x3 a, GradFloat4x3 b)
{
    return GradFloat4x3(a.r0 * b.r0, a.r1 * b.r1, a.r2 * b.r2, a.r3 * b.r3);
}
GradFloat4x3 operator/(GradFloat4x3 a, GradFloat4x3 b)
{
    return GradFloat4x3(a.r0 / b.r0, a.r1 / b.r1, a.r2 / b.r2, a.r3 / b.r3);
}
__prefix GradFloat4x3 operator-(GradFloat4x3 a) { return GradFloat4x3(-a.r0, -a.r1, -a.r2, -a.r3); }

struct GradFloat4x4
{
    GradFloat4 r0;
    GradFloat4 r1;
    GradFloat4 r2;
    GradFloat4 r3;

    __init() { r0 = GradFloat4(); r1 = GradFloat4(); r2 = GradFloat4(); r3 = GradFloat4(); }
    __init(GradFloat4 a0, GradFloat4 a1, GradFloat4 a2, GradFloat4 a3)
    {
        r0 = a0;
        r1 = a1;
        r2 = a2;
        r3 = a3;
    }
    __init(GradFloat s00, GradFloat s01, GradFloat s02, GradFloat s03, GradFloat s10, GradFloat s11, GradFloat s12, GradFloat s13, GradFloat s20, GradFloat s21, GradFloat s22, GradFloat s23, GradFloat s30, GradFloat s31, GradFloat s32, GradFloat s33)
    {
        r0 = GradFloat4(s00, s01, s02, s03);
        r1 = GradFloat4(s10, s11, s12, s13);
        r2 = GradFloat4(s20, s21, s22, s23);
        r3 = GradFloat4(s30, s31, s32, s33);
    }
    __implicit_conversion __init(float4x4 x)
    {
        r0 = GradFloat4(x[0]);
        r1 = GradFloat4(x[1]);
        r2 = GradFloat4(x[2]);
        r3 = GradFloat4(x[3]);
    }
    __implicit_conversion __init(float x) { GradFloat4 row = GradFloat4(x); r0 = row; r1 = row; r2 = row; r3 = row; }
    __implicit_conversion __init(int x) { GradFloat4 row = GradFloat4(float(x)); r0 = row; r1 = row; r2 = row; r3 = row; }
    __implicit_conversion __init(uint x) { GradFloat4 row = GradFloat4(float(x)); r0 = row; r1 = row; r2 = row; r3 = row; }
    __subscript(int i) -> GradFloat4
    {
        get { return (i == 0 ? r0 : (i == 1 ? r1 : (i == 2 ? r2 : r3))); }
        set
        {
            if (i == 0) r0 = newValue;
            else if (i == 1) r1 = newValue;
            else if (i == 2) r2 = newValue;
            else r3 = newValue;
        }
    }
};
GradFloat4x4 operator+(GradFloat4x4 a, GradFloat4x4 b)
{
    return GradFloat4x4(a.r0 + b.r0, a.r1 + b.r1, a.r2 + b.r2, a.r3 + b.r3);
}
GradFloat4x4 operator-(GradFloat4x4 a, GradFloat4x4 b)
{
    return GradFloat4x4(a.r0 - b.r0, a.r1 - b.r1, a.r2 - b.r2, a.r3 - b.r3);
}
GradFloat4x4 operator*(GradFloat4x4 a, GradFloat4x4 b)
{
    return GradFloat4x4(a.r0 * b.r0, a.r1 * b.r1, a.r2 * b.r2, a.r3 * b.r3);
}
GradFloat4x4 operator/(GradFloat4x4 a, GradFloat4x4 b)
{
    return GradFloat4x4(a.r0 / b.r0, a.r1 / b.r1, a.r2 / b.r2, a.r3 / b.r3);
}
__prefix GradFloat4x4 operator-(GradFloat4x4 a) { return GradFloat4x4(-a.r0, -a.r1, -a.r2, -a.r3); }

GradFloat2x2 mul(GradFloat2x2 a, GradFloat2x2 b) { return GradFloat2x2(mul(a.r0, b), mul(a.r1, b)); }
GradFloat2x3 mul(GradFloat2x2 a, GradFloat2x3 b) { return GradFloat2x3(mul(a.r0, b), mul(a.r1, b)); }
GradFloat2x4 mul(GradFloat2x2 a, GradFloat2x4 b) { return GradFloat2x4(mul(a.r0, b), mul(a.r1, b)); }
GradFloat2x2 mul(GradFloat2x3 a, GradFloat3x2 b) { return GradFloat2x2(mul(a.r0, b), mul(a.r1, b)); }
GradFloat2x3 mul(GradFloat2x3 a, GradFloat3x3 b) { return GradFloat2x3(mul(a.r0, b), mul(a.r1, b)); }
GradFloat2x4 mul(GradFloat2x3 a, GradFloat3x4 b) { return GradFloat2x4(mul(a.r0, b), mul(a.r1, b)); }
GradFloat2x2 mul(GradFloat2x4 a, GradFloat4x2 b) { return GradFloat2x2(mul(a.r0, b), mul(a.r1, b)); }
GradFloat2x3 mul(GradFloat2x4 a, GradFloat4x3 b) { return GradFloat2x3(mul(a.r0, b), mul(a.r1, b)); }
GradFloat2x4 mul(GradFloat2x4 a, GradFloat4x4 b) { return GradFloat2x4(mul(a.r0, b), mul(a.r1, b)); }
GradFloat3x2 mul(GradFloat3x2 a, GradFloat2x2 b) { return GradFloat3x2(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b)); }
GradFloat3x3 mul(GradFloat3x2 a, GradFloat2x3 b) { return GradFloat3x3(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b)); }
GradFloat3x4 mul(GradFloat3x2 a, GradFloat2x4 b) { return GradFloat3x4(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b)); }
GradFloat3x2 mul(GradFloat3x3 a, GradFloat3x2 b) { return GradFloat3x2(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b)); }
GradFloat3x3 mul(GradFloat3x3 a, GradFloat3x3 b) { return GradFloat3x3(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b)); }
GradFloat3x4 mul(GradFloat3x3 a, GradFloat3x4 b) { return GradFloat3x4(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b)); }
GradFloat3x2 mul(GradFloat3x4 a, GradFloat4x2 b) { return GradFloat3x2(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b)); }
GradFloat3x3 mul(GradFloat3x4 a, GradFloat4x3 b) { return GradFloat3x3(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b)); }
GradFloat3x4 mul(GradFloat3x4 a, GradFloat4x4 b) { return GradFloat3x4(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b)); }
GradFloat4x2 mul(GradFloat4x2 a, GradFloat2x2 b) { return GradFloat4x2(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b), mul(a.r3, b)); }
GradFloat4x3 mul(GradFloat4x2 a, GradFloat2x3 b) { return GradFloat4x3(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b), mul(a.r3, b)); }
GradFloat4x4 mul(GradFloat4x2 a, GradFloat2x4 b) { return GradFloat4x4(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b), mul(a.r3, b)); }
GradFloat4x2 mul(GradFloat4x3 a, GradFloat3x2 b) { return GradFloat4x2(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b), mul(a.r3, b)); }
GradFloat4x3 mul(GradFloat4x3 a, GradFloat3x3 b) { return GradFloat4x3(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b), mul(a.r3, b)); }
GradFloat4x4 mul(GradFloat4x3 a, GradFloat3x4 b) { return GradFloat4x4(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b), mul(a.r3, b)); }
GradFloat4x2 mul(GradFloat4x4 a, GradFloat4x2 b) { return GradFloat4x2(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b), mul(a.r3, b)); }
GradFloat4x3 mul(GradFloat4x4 a, GradFloat4x3 b) { return GradFloat4x3(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b), mul(a.r3, b)); }
GradFloat4x4 mul(GradFloat4x4 a, GradFloat4x4 b) { return GradFloat4x4(mul(a.r0, b), mul(a.r1, b), mul(a.r2, b), mul(a.r3, b)); }
GradFloat2 mul(GradFloat2 v, GradFloat2x2 m) { return m.r0 * v.x + m.r1 * v.y; }
GradFloat2 mul(GradFloat2x2 m, GradFloat2 v) { return GradFloat2(dot(m.r0, v), dot(m.r1, v)); }
GradFloat2x2 transpose(GradFloat2x2 m) { return GradFloat2x2(GradFloat2(m.r0.x, m.r1.x), GradFloat2(m.r0.y, m.r1.y)); }
GradFloat3 mul(GradFloat2 v, GradFloat2x3 m) { return m.r0 * v.x + m.r1 * v.y; }
GradFloat2 mul(GradFloat2x3 m, GradFloat3 v) { return GradFloat2(dot(m.r0, v), dot(m.r1, v)); }
GradFloat3x2 transpose(GradFloat2x3 m) { return GradFloat3x2(GradFloat2(m.r0.x, m.r1.x), GradFloat2(m.r0.y, m.r1.y), GradFloat2(m.r0.z, m.r1.z)); }
GradFloat4 mul(GradFloat2 v, GradFloat2x4 m) { return m.r0 * v.x + m.r1 * v.y; }
GradFloat2 mul(GradFloat2x4 m, GradFloat4 v) { return GradFloat2(dot(m.r0, v), dot(m.r1, v)); }
GradFloat4x2 transpose(GradFloat2x4 m) { return GradFloat4x2(GradFloat2(m.r0.x, m.r1.x), GradFloat2(m.r0.y, m.r1.y), GradFloat2(m.r0.z, m.r1.z), GradFloat2(m.r0.w, m.r1.w)); }
GradFloat2 mul(GradFloat3 v, GradFloat3x2 m) { return m.r0 * v.x + m.r1 * v.y + m.r2 * v.z; }
GradFloat3 mul(GradFloat3x2 m, GradFloat2 v) { return GradFloat3(dot(m.r0, v), dot(m.r1, v), dot(m.r2, v)); }
GradFloat2x3 transpose(GradFloat3x2 m) { return GradFloat2x3(GradFloat3(m.r0.x, m.r1.x, m.r2.x), GradFloat3(m.r0.y, m.r1.y, m.r2.y)); }
GradFloat3 mul(GradFloat3 v, GradFloat3x3 m) { return m.r0 * v.x + m.r1 * v.y + m.r2 * v.z; }
GradFloat3 mul(GradFloat3x3 m, GradFloat3 v) { return GradFloat3(dot(m.r0, v), dot(m.r1, v), dot(m.r2, v)); }
GradFloat3x3 transpose(GradFloat3x3 m) { return GradFloat3x3(GradFloat3(m.r0.x, m.r1.x, m.r2.x), GradFloat3(m.r0.y, m.r1.y, m.r2.y), GradFloat3(m.r0.z, m.r1.z, m.r2.z)); }
GradFloat4 mul(GradFloat3 v, GradFloat3x4 m) { return m.r0 * v.x + m.r1 * v.y + m.r2 * v.z; }
GradFloat3 mul(GradFloat3x4 m, GradFloat4 v) { return GradFloat3(dot(m.r0, v), dot(m.r1, v), dot(m.r2, v)); }
GradFloat4x3 transpose(GradFloat3x4 m) { return GradFloat4x3(GradFloat3(m.r0.x, m.r1.x, m.r2.x), GradFloat3(m.r0.y, m.r1.y, m.r2.y), GradFloat3(m.r0.z, m.r1.z, m.r2.z), GradFloat3(m.r0.w, m.r1.w, m.r2.w)); }
GradFloat2 mul(GradFloat4 v, GradFloat4x2 m) { return m.r0 * v.x + m.r1 * v.y + m.r2 * v.z + m.r3 * v.w; }
GradFloat4 mul(GradFloat4x2 m, GradFloat2 v) { return GradFloat4(dot(m.r0, v), dot(m.r1, v), dot(m.r2, v), dot(m.r3, v)); }
GradFloat2x4 transpose(GradFloat4x2 m) { return GradFloat2x4(GradFloat4(m.r0.x, m.r1.x, m.r2.x, m.r3.x), GradFloat4(m.r0.y, m.r1.y, m.r2.y, m.r3.y)); }
GradFloat3 mul(GradFloat4 v, GradFloat4x3 m) { return m.r0 * v.x + m.r1 * v.y + m.r2 * v.z + m.r3 * v.w; }
GradFloat4 mul(GradFloat4x3 m, GradFloat3 v) { return GradFloat4(dot(m.r0, v), dot(m.r1, v), dot(m.r2, v), dot(m.r3, v)); }
GradFloat3x4 transpose(GradFloat4x3 m) { return GradFloat3x4(GradFloat4(m.r0.x, m.r1.x, m.r2.x, m.r3.x), GradFloat4(m.r0.y, m.r1.y, m.r2.y, m.r3.y), GradFloat4(m.r0.z, m.r1.z, m.r2.z, m.r3.z)); }
GradFloat4 mul(GradFloat4 v, GradFloat4x4 m) { return m.r0 * v.x + m.r1 * v.y + m.r2 * v.z + m.r3 * v.w; }
GradFloat4 mul(GradFloat4x4 m, GradFloat4 v) { return GradFloat4(dot(m.r0, v), dot(m.r1, v), dot(m.r2, v), dot(m.r3, v)); }
GradFloat4x4 transpose(GradFloat4x4 m) { return GradFloat4x4(GradFloat4(m.r0.x, m.r1.x, m.r2.x, m.r3.x), GradFloat4(m.r0.y, m.r1.y, m.r2.y, m.r3.y), GradFloat4(m.r0.z, m.r1.z, m.r2.z, m.r3.z), GradFloat4(m.r0.w, m.r1.w, m.r2.w, m.r3.w)); }

extension int { __init(GradFloat x) { this = int(x.value); } }
extension int2 { __init(GradFloat2 x) { this = int2(x.value); } }
extension int3 { __init(GradFloat3 x) { this = int3(x.value); } }
extension int4 { __init(GradFloat4 x) { this = int4(x.value); } }
extension uint { __init(GradFloat x) { this = uint(x.value); } }
extension uint2 { __init(GradFloat2 x) { this = uint2(x.value); } }
extension uint3 { __init(GradFloat3 x) { this = uint3(x.value); } }
extension uint4 { __init(GradFloat4 x) { this = uint4(x.value); } }
extension bool { __init(GradFloat x) { this = x.value != 0.0; } }

struct GradTexture2D
{
    Texture2D tex;
    __implicit_conversion __init(Texture2D t) { tex = t; }
    GradFloat4 Sample(SamplerState s, GradFloat2 location)
    {
        return gradSampled(tex.SampleGrad(s, location.value, location.dx, location.dy));
    }
    GradFloat4 SampleBias(SamplerState s, GradFloat2 location, GradFloat bias)
    {
        float scale = exp2(bias.value);
        return gradSampled(tex.SampleGrad(s, location.value, location.dx * scale, location.dy * scale));
    }
    GradFloat4 SampleLevel(SamplerState s, GradFloat2 location, GradFloat lod)
    {
        return gradSampled(tex.SampleLevel(s, location.value, lod.value));
    }
    GradFloat4 SampleGrad(SamplerState s, GradFloat2 location, GradFloat2 gradX, GradFloat2 gradY)
    {
        return gradSampled(tex.SampleGrad(s, location.value, gradX.value, gradY.value));
    }
    GradFloat4 Load(int3 location) { return gradSampled(tex.Load(location)); }
    GradFloat4 Gather(SamplerState s, GradFloat2 location) { return gradSampled(tex.Gather(s, location.value)); }
    GradFloat4 GatherRed(SamplerState s, GradFloat2 location) { return gradSampled(tex.GatherRed(s, location.value)); }
    GradFloat4 GatherGreen(SamplerState s, GradFloat2 location) { return gradSampled(tex.GatherGreen(s, location.value)); }
    GradFloat4 GatherBlue(SamplerState s, GradFloat2 location) { return gradSampled(tex.GatherBlue(s, location.value)); }
    GradFloat4 GatherAlpha(SamplerState s, GradFloat2 location) { return gradSampled(tex.GatherAlpha(s, location.value)); }
    void GetDimensions(out uint width, out uint height) { tex.GetDimensions(width, height); }
    void GetDimensions(uint mip, out uint width, out uint height, out uint levels) { tex.GetDimensions(mip, width, height, levels); }
    GradFloat CalculateLevelOfDetailUnclamped(SamplerState s, GradFloat2 location)
    {
        uint width, height;
        tex.GetDimensions(width, height);
        float2 size = float2(width, height);
        return gradSampledScalar(log2(max(length(location.dx * size), length(location.dy * size))));
    }
    GradFloat CalculateLevelOfDetail(SamplerState s, GradFloat2 location)
    {
        uint width, height, levels;
        tex.GetDimensions(0, width, height, levels);
        return gradSampledScalar(clamp(CalculateLevelOfDetailUnclamped(s, location).value, 0.0, float(levels - 1)));
    }
};

struct GradTexture2DArray
{
    Texture2DArray tex;
    __implicit_conversion __init(Texture2DArray t) { tex = t; }
    GradFloat4 Sample(SamplerState s, GradFloat3 location)
    {
        return gradSampled(tex.SampleGrad(s, location.value, location.dx.xy, location.dy.xy));
    }
    GradFloat4 SampleBias(SamplerState s, GradFloat3 location, GradFloat bias)
    {
        float scale = exp2(bias.value);
        return gradSampled(tex.SampleGrad(s, location.value, location.dx.xy * scale, location.dy.xy * scale));
    }
    GradFloat4 SampleLevel(SamplerState s, GradFloat3 location, GradFloat lod)
    {
        return gradSampled(tex.SampleLevel(s, location.value, lod.value));
    }
    GradFloat4 SampleGrad(SamplerState s, GradFloat3 location, GradFloat2 gradX, GradFloat2 gradY)
    {
        return gradSampled(tex.SampleGrad(s, location.value, gradX.value, gradY.value));
    }
    GradFloat4 Load(int4 location) { return gradSampled(tex.Load(location)); }
    GradFloat4 Gather(SamplerState s, GradFloat3 location) { return gradSampled(tex.Gather(s, location.value)); }
    GradFloat4 GatherRed(SamplerState s, GradFloat3 location) { return gradSampled(tex.GatherRed(s, location.value)); }
    GradFloat4 GatherGreen(SamplerState s, GradFloat3 location) { return gradSampled(tex.GatherGreen(s, location.value)); }
    GradFloat4 GatherBlue(SamplerState s, GradFloat3 location) { return gradSampled(tex.GatherBlue(s, location.value)); }
    GradFloat4 GatherAlpha(SamplerState s, GradFloat3 location) { return gradSampled(tex.GatherAlpha(s, location.value)); }
    void GetDimensions(out uint width, out uint height, out uint elements) { tex.GetDimensions(width, height, elements); }
    GradFloat CalculateLevelOfDetailUnclamped(SamplerState s, GradFloat3 location)
    {
        uint width, height, elements;
        tex.GetDimensions(width, height, elements);
        float2 size = float2(width, height);
        return gradSampledScalar(log2(max(length(location.dx.xy * size), length(location.dy.xy * size))));
    }
    GradFloat CalculateLevelOfDetail(SamplerState s, GradFloat3 location)
    {
        uint width, height, elements, levels;
        tex.GetDimensions(0, width, height, elements, levels);
        return gradSampledScalar(clamp(CalculateLevelOfDetailUnclamped(s, location).value, 0.0, float(levels - 1)));
    }
};

struct GradTexture3D
{
    Texture3D tex;
    __implicit_conversion __init(Texture3D t) { tex = t; }
    GradFloat4 Sample(SamplerState s, GradFloat3 location)
    {
        return gradSampled(tex.SampleGrad(s, location.value, location.dx, location.dy));
    }
    GradFloat4 SampleBias(SamplerState s, GradFloat3 location, GradFloat bias)
    {
        float scale = exp2(bias.value);
        return gradSampled(tex.SampleGrad(s, location.value, location.dx * scale, location.dy * scale));
    }
    GradFloat4 SampleLevel(SamplerState s, GradFloat3 location, GradFloat lod)
    {
        return gradSampled(tex.SampleLevel(s, location.value, lod.value));
    }
    GradFloat4 SampleGrad(SamplerState s, GradFloat3 location, GradFloat3 gradX, GradFloat3 gradY)
    {
        return gradSampled(tex.SampleGrad(s, location.value, gradX.value, gradY.value));
    }
    GradFloat4 Load(int4 location) { return gradSampled(tex.Load(location)); }
    void GetDimensions(out uint width, out uint height, out uint depth) { tex.GetDimensions(width, height, depth); }
    GradFloat CalculateLevelOfDetailUnclamped(SamplerState s, GradFloat3 location)
    {
        uint width, height, depth;
        tex.GetDimensions(width, height, depth);
        float3 size = float3(width, height, depth);
        return gradSampledScalar(log2(max(length(location.dx * size), length(location.dy * size))));
    }
    GradFloat CalculateLevelOfDetail(SamplerState s, GradFloat3 location)
    {
        uint width, height, depth, levels;
        tex.GetDimensions(0, width, height, depth, levels);
        return gradSampledScalar(clamp(CalculateLevelOfDetailUnclamped(s, location).value, 0.0, float(levels - 1)));
    }
};

struct GradTextureCube
{
    TextureCube tex;
    __implicit_conversion __init(TextureCube t) { tex = t; }
    GradFloat4 Sample(SamplerState s, GradFloat3 location)
    {
        return gradSampled(tex.SampleGrad(s, location.value, location.dx, location.dy));
    }
    GradFloat4 SampleBias(SamplerState s, GradFloat3 location, GradFloat bias)
    {
        float scale = exp2(bias.value);
        return gradSampled(tex.SampleGrad(s, location.value, location.dx * scale, location.dy * scale));
    }
    GradFloat4 SampleLevel(SamplerState s, GradFloat3 location, GradFloat lod)
    {
        return gradSampled(tex.SampleLevel(s, location.value, lod.value));
    }
    GradFloat4 SampleGrad(SamplerState s, GradFloat3 location, GradFloat3 gradX, GradFloat3 gradY)
    {
        return gradSampled(tex.SampleGrad(s, location.value, gradX.value, gradY.value));
    }
    void GetDimensions(out uint width, out uint height) { tex.GetDimensions(width, height); }
};

struct GradWorldCoord
{
    int3 tile;
    GradFloat3 offset;
    __implicit_conversion __init(WorldCoord coord) { tile = coord.tile; offset = GradFloat3(coord.offset); }
};

