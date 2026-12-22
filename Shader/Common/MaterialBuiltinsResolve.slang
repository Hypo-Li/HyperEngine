#pragma once

#if RHI_BACKEND == RHI_BACKEND_WEBGPU && !RESOLVE_GRAD

// 当前 lane 在 quad 里的序号, 由 compute 入口在调用 evaluateMaterial 之前写入
static uint gQuadLane;

float softDdx(float v)
{
    float other = QuadReadAcrossX(v);
    return (gQuadLane & 1u) != 0u ? v - other : other - v;
}

vector<float, N> softDdx<let N : int>(vector<float, N> v)
{
    vector<float, N> other = QuadReadAcrossX(v);
    return (gQuadLane & 1u) != 0u ? v - other : other - v;
}

float softDdy(float v)
{
    float other = QuadReadAcrossY(v);
    return (gQuadLane & 2u) != 0u ? v - other : other - v;
}

vector<float, N> softDdy<let N : int>(vector<float, N> v)
{
    vector<float, N> other = QuadReadAcrossY(v);
    return (gQuadLane & 2u) != 0u ? v - other : other - v;
}

float softDdxCoarse(float v)
{
    float d = softDdx(v);
    return (gQuadLane & 2u) == 0u ? d : QuadReadAcrossY(d);
}

vector<float, N> softDdxCoarse<let N : int>(vector<float, N> v)
{
    vector<float, N> d = softDdx(v);
    return (gQuadLane & 2u) == 0u ? d : QuadReadAcrossY(d);
}

float softDdyCoarse(float v)
{
    float d = softDdy(v);
    return (gQuadLane & 1u) == 0u ? d : QuadReadAcrossX(d);
}

vector<float, N> softDdyCoarse<let N : int>(vector<float, N> v)
{
    vector<float, N> d = softDdy(v);
    return (gQuadLane & 1u) == 0u ? d : QuadReadAcrossX(d);
}

float softFwidth(float v)
{
    return abs(softDdx(v)) + abs(softDdy(v));
}

vector<float, N> softFwidth<let N : int>(vector<float, N> v)
{
    return abs(softDdx(v)) + abs(softDdy(v));
}

struct QuadTexture2D
{
    Texture2D tex;

    float4 Sample(SamplerState s, float2 location)
    {
        return tex.SampleGrad(s, location, softDdx(location), softDdy(location));
    }

    float4 SampleBias(SamplerState s, float2 location, float bias)
    {
        const float scale = exp2(bias);
        return tex.SampleGrad(s, location, softDdx(location) * scale, softDdy(location) * scale);
    }

    float4 SampleLevel(SamplerState s, float2 location, float lod)
    {
        return tex.SampleLevel(s, location, lod);
    }

    float4 SampleGrad(SamplerState s, float2 location, float2 gradX, float2 gradY)
    {
        return tex.SampleGrad(s, location, gradX, gradY);
    }

    float4 Load(int3 location)
    {
        return tex.Load(location);
    }

    float4 Gather(SamplerState s, float2 location)
    {
        return tex.Gather(s, location);
    }

    float4 GatherRed(SamplerState s, float2 location)
    {
        return tex.GatherRed(s, location);
    }

    float4 GatherGreen(SamplerState s, float2 location)
    {
        return tex.GatherGreen(s, location);
    }

    float4 GatherBlue(SamplerState s, float2 location)
    {
        return tex.GatherBlue(s, location);
    }

    float4 GatherAlpha(SamplerState s, float2 location)
    {
        return tex.GatherAlpha(s, location);
    }

    void GetDimensions(out uint width, out uint height)
    {
        tex.GetDimensions(width, height);
    }

    float CalculateLevelOfDetailUnclamped(SamplerState s, float2 location)
    {
        uint width, height;
        tex.GetDimensions(width, height);
        const float2 size = float2(width, height);
        return log2(max(length(softDdx(location) * size), length(softDdy(location) * size)));
    }

    float CalculateLevelOfDetail(SamplerState s, float2 location)
    {
        uint width, height, levels;
        tex.GetDimensions(0, width, height, levels);
        return clamp(CalculateLevelOfDetailUnclamped(s, location), 0.0, float(levels - 1));
    }
};

struct QuadTexture2DArray
{
    Texture2DArray tex;

    float4 Sample(SamplerState s, float3 location)
    {
        return tex.SampleGrad(s, location, softDdx(location.xy), softDdy(location.xy));
    }

    float4 SampleBias(SamplerState s, float3 location, float bias)
    {
        const float scale = exp2(bias);
        return tex.SampleGrad(s, location, softDdx(location.xy) * scale, softDdy(location.xy) * scale);
    }

    float4 SampleLevel(SamplerState s, float3 location, float lod)
    {
        return tex.SampleLevel(s, location, lod);
    }

    float4 SampleGrad(SamplerState s, float3 location, float2 gradX, float2 gradY)
    {
        return tex.SampleGrad(s, location, gradX, gradY);
    }

    float4 Load(int4 location)
    {
        return tex.Load(location);
    }

    float4 Gather(SamplerState s, float3 location)
    {
        return tex.Gather(s, location);
    }

    float4 GatherRed(SamplerState s, float3 location)
    {
        return tex.GatherRed(s, location);
    }

    float4 GatherGreen(SamplerState s, float3 location)
    {
        return tex.GatherGreen(s, location);
    }

    float4 GatherBlue(SamplerState s, float3 location)
    {
        return tex.GatherBlue(s, location);
    }

    float4 GatherAlpha(SamplerState s, float3 location)
    {
        return tex.GatherAlpha(s, location);
    }

    void GetDimensions(out uint width, out uint height, out uint elements)
    {
        tex.GetDimensions(width, height, elements);
    }

    float CalculateLevelOfDetailUnclamped(SamplerState s, float3 location)
    {
        uint width, height, elements;
        tex.GetDimensions(width, height, elements);
        const float2 size = float2(width, height);
        return log2(max(length(softDdx(location.xy) * size), length(softDdy(location.xy) * size)));
    }

    float CalculateLevelOfDetail(SamplerState s, float3 location)
    {
        uint width, height, elements, levels;
        tex.GetDimensions(0, width, height, elements, levels);
        return clamp(CalculateLevelOfDetailUnclamped(s, location), 0.0, float(levels - 1));
    }
};

struct QuadTexture3D
{
    Texture3D tex;

    float4 Sample(SamplerState s, float3 location)
    {
        return tex.SampleGrad(s, location, softDdx(location), softDdy(location));
    }

    float4 SampleBias(SamplerState s, float3 location, float bias)
    {
        const float scale = exp2(bias);
        return tex.SampleGrad(s, location, softDdx(location) * scale, softDdy(location) * scale);
    }

    float4 SampleLevel(SamplerState s, float3 location, float lod)
    {
        return tex.SampleLevel(s, location, lod);
    }

    float4 SampleGrad(SamplerState s, float3 location, float3 gradX, float3 gradY)
    {
        return tex.SampleGrad(s, location, gradX, gradY);
    }

    float4 Load(int4 location)
    {
        return tex.Load(location);
    }

    void GetDimensions(out uint width, out uint height, out uint depth)
    {
        tex.GetDimensions(width, height, depth);
    }

    float CalculateLevelOfDetailUnclamped(SamplerState s, float3 location)
    {
        uint width, height, depth;
        tex.GetDimensions(width, height, depth);
        const float3 size = float3(width, height, depth);
        return log2(max(length(softDdx(location) * size), length(softDdy(location) * size)));
    }

    float CalculateLevelOfDetail(SamplerState s, float3 location)
    {
        uint width, height, depth, levels;
        tex.GetDimensions(0, width, height, depth, levels);
        return clamp(CalculateLevelOfDetailUnclamped(s, location), 0.0, float(levels - 1));
    }
};

struct QuadTextureCube
{
    TextureCube tex;

    float4 Sample(SamplerState s, float3 location)
    {
        return tex.SampleGrad(s, location, softDdx(location), softDdy(location));
    }

    float4 SampleBias(SamplerState s, float3 location, float bias)
    {
        const float scale = exp2(bias);
        return tex.SampleGrad(s, location, softDdx(location) * scale, softDdy(location) * scale);
    }

    float4 SampleLevel(SamplerState s, float3 location, float lod)
    {
        return tex.SampleLevel(s, location, lod);
    }

    float4 SampleGrad(SamplerState s, float3 location, float3 gradX, float3 gradY)
    {
        return tex.SampleGrad(s, location, gradX, gradY);
    }

    void GetDimensions(out uint width, out uint height)
    {
        tex.GetDimensions(width, height);
    }
};

#define Texture2D QuadTexture2D
#define Texture2DArray QuadTexture2DArray
#define Texture3D QuadTexture3D
#define TextureCube QuadTextureCube

#define ddx softDdx
#define ddx_fine softDdx
#define ddx_coarse softDdxCoarse
#define ddy softDdy
#define ddy_fine softDdy
#define ddy_coarse softDdyCoarse
#define fwidth softFwidth

#endif
