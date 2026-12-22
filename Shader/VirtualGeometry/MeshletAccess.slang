#pragma once
#include "Common.slang"

#ifndef MESHLET_ACCESS_SET
#define MESHLET_ACCESS_SET 2
#endif
#ifndef MESHLET_ACCESS_PAGEPOOL_BINDING
#define MESHLET_ACCESS_PAGEPOOL_BINDING 8
#endif
#ifndef MESHLET_ACCESS_PAGETABLE_BINDING
#define MESHLET_ACCESS_PAGETABLE_BINDING 9
#endif

[[vk::binding(MESHLET_ACCESS_PAGEPOOL_BINDING, MESHLET_ACCESS_SET)]]
StructuredBuffer<uint> PagePool;

[[vk::binding(MESHLET_ACCESS_PAGETABLE_BINDING, MESHLET_ACCESS_SET)]]
StructuredBuffer<uint> PageTable;

uint getPageBase(uint pageId)
{
    return PageTable[pageId];
}

uint getPageMeshletCount(uint pageBase)
{
    return PagePool[pageBase] & 0xFFFFu;
}

uint4 loadMeshletRow(uint pageBase, uint meshletCount, uint row, uint meshlet)
{
    const uint index = pageBase + 4u + (row * meshletCount + meshlet) * 4u;
    return uint4(PagePool[index], PagePool[index + 1u], PagePool[index + 2u], PagePool[index + 3u]);
}

uint readPageBits(uint baseDword, uint bitOffset, uint bitCount)
{
    if (bitCount == 0u)
        return 0u;

    const uint dword = baseDword + (bitOffset >> 5u);
    const uint shift = bitOffset & 31u;
    uint value = PagePool[dword] >> shift;
    if (shift + bitCount > 32u)
        value |= PagePool[dword + 1u] << (32u - shift);
    return bitCount == 32u ? value : (value & ((1u << bitCount) - 1u));
}

uint decodeTriangleVertexIndex(uint pageBase, uint4 row0, uint4 row1, uint triangle, uint corner)
{
    const uint bitsPerIndex = (row1.w & 7u) + 1u;
    const uint indexByteOffset = row0.y >> 8u;
    const uint stride = bitsPerIndex + 10u;
    const uint packed = readPageBits(pageBase + (indexByteOffset >> 2u), triangle * stride, stride);
    const uint baseIndex = packed & ((1u << bitsPerIndex) - 1u);
    if (corner == 0u)
        return baseIndex;
    if (corner == 1u)
        return baseIndex + ((packed >> bitsPerIndex) & 31u);
    return baseIndex + ((packed >> (bitsPerIndex + 5u)) & 31u);
}

uint3 decodeTriangleVertexIndices(uint pageBase, uint4 row0, uint4 row1, uint triangle)
{
    const uint bitsPerIndex = (row1.w & 7u) + 1u;
    const uint indexByteOffset = row0.y >> 8u;
    const uint stride = bitsPerIndex + 10u;
    const uint packed = readPageBits(pageBase + (indexByteOffset >> 2u), triangle * stride, stride);
    const uint baseIndex = packed & ((1u << bitsPerIndex) - 1u);
    return uint3(
        baseIndex,
        baseIndex + ((packed >> bitsPerIndex) & 31u),
        baseIndex + ((packed >> (bitsPerIndex + 5u)) & 31u)
    );
}

float3 decodeVertexPosition(uint pageBase, uint4 row0, uint4 row1, uint vertex)
{
    const uint positionByteOffset = row0.x >> 14u;
    const uint bitsX = (row1.w >> 9u) & 31u;
    const uint bitsY = (row1.w >> 14u) & 31u;
    const uint bitsZ = (row1.w >> 19u) & 31u;
    const int precision = int((row1.w >> 3u) & 63u) - 20;

    const uint baseDword = pageBase + (positionByteOffset >> 2u);
    const uint bitOffset = vertex * (bitsX + bitsY + bitsZ);
    const uint quantizedX = readPageBits(baseDword, bitOffset, bitsX);
    const uint quantizedY = readPageBits(baseDword, bitOffset + bitsX, bitsY);
    const uint quantizedZ = readPageBits(baseDword, bitOffset + bitsX + bitsY, bitsZ);
    const int3 quantized = int3(asint(row1.x), asint(row1.y), asint(row1.z)) + int3(quantizedX, quantizedY, quantizedZ);
    return float3(quantized) * exp2(-float(precision));
}

uint getTriangleMaterialSlot(uint pageBase, uint4 row5, uint triangle)
{
    const uint info = row5.w;
    if ((info & 0xFE000000u) != 0xFE000000u)
    {
        const uint length0 = ((info >> 18u) & 127u) + 1u;
        const uint length1 = (info >> 25u) & 127u;
        const uint slot = triangle < length0 ? 0u : (triangle < length0 + length1 ? 1u : 2u);
        return (info >> (slot * 6u)) & 63u;
    }
    const uint offset = info & 0x7FFFFu;
    const uint count = ((info >> 19u) & 63u) + 1u;
    for (uint i = 0u; i < count; ++i)
    {
        const uint range = PagePool[pageBase + offset + i];
        const uint start = range & 255u;
        if (triangle >= start && triangle < start + ((range >> 8u) & 255u))
            return (range >> 16u) & 63u;
    }
    return 0u;
}

uint attributeBase(uint pageBase, uint4 row5)
{
    return pageBase + ((row5.x & 0x3FFFFFu) >> 2u);
}

uint attributeBitOffset(uint4 row5, uint vertex)
{
    return vertex * (row5.x >> 22u);
}

float3 decodeVertexNormal(uint pageBase, uint4 row1, uint4 row5, uint vertex)
{
    const uint bits = (row1.w >> 24u) & 15u;
    if (bits == 0u)
        return float3(0.0, 0.0, 1.0);
    const uint offset = attributeBitOffset(row5, vertex);
    const uint base = attributeBase(pageBase, row5);
    const float scale = 2.0 / float((1u << bits) - 1u);
    float2 xy = float2(readPageBits(base, offset, bits), readPageBits(base, offset + bits, bits)) * scale - 1.0;
    const float z = 1.0 - abs(xy.x) - abs(xy.y);
    const float t = clamp(-z, 0.0, 1.0);
    xy.x += xy.x >= 0.0 ? -t : t;
    xy.y += xy.y >= 0.0 ? -t : t;
    return normalize(float3(xy, z));
}

float4 decodeVertexTangent(uint pageBase, uint4 row1, uint4 row5, uint vertex)
{
    float3 normal = decodeVertexNormal(pageBase, row1, row5, vertex);
    const bool swapXZ = abs(normal.z) > abs(normal.x);
    if (swapXZ) normal = normal.zyx;
    const float3 referenceX = normalize(float3(-normal.y, normal.x, 0.0));
    const float3 referenceY = cross(normal, referenceX);
    const uint bits = (row1.w >> 28u) & 15u;
    const bool hasTangents = (row5.y & (1u << 22u)) != 0u;
    const uint offset = attributeBitOffset(row5, vertex) + 2u * ((row1.w >> 24u) & 15u);
    const uint packed = hasTangents ? readPageBits(attributeBase(pageBase, row5), offset, bits + 1u) : 0u;
    const uint angleBits = bits == 0u ? 0u : packed & ((1u << bits) - 1u);
    const float angle = float(angleBits) * (6.283185307179586 / float(1u << bits));
    float3 tangent = referenceX * cos(angle) + referenceY * sin(angle);
    if (swapXZ) tangent = tangent.zyx;
    return float4(tangent, (packed & (1u << bits)) != 0u ? -1.0 : 1.0);
}

float4 decodeVertexColor(uint pageBase, uint4 row0, uint4 row1, uint4 row5, uint vertex)
{
    uint offset = attributeBitOffset(row5, vertex) + 2u * ((row1.w >> 24u) & 15u);
    if ((row5.y & (1u << 22u)) != 0u) offset += ((row1.w >> 28u) & 15u) + 1u;
    float4 color;
    for (uint channel = 0u; channel < 4u; ++channel)
    {
        const uint bits = (row0.w >> (channel * 4u)) & 15u;
        const uint delta = (row5.y & (1u << 27u)) != 0u ? readPageBits(attributeBase(pageBase, row5), offset, bits) : 0u;
        color[channel] = float(((row0.z >> (channel * 8u)) & 255u) + delta) / 255.0;
        offset += bits;
    }
    return color;
}

float decodeTexCoordValue(uint ordered)
{
    const uint magnitude = ordered ^ ((ordered & 0x80000u) != 0u ? 0x80000u : 0x7FFFFu);
    const float value = magnitude < 0x4000u ? float(magnitude) / 16384.0 : asfloat((magnitude << 9u) + 0x3F000000u);
    return (ordered & 0x80000u) != 0u ? value : -value;
}

float2 decodeVertexTexCoord(uint pageBase, uint4 row0, uint4 row1, uint4 row5, uint vertex, uint texCoordIndex)
{
    if (texCoordIndex >= ((row5.y >> 24u) & 7u)) return float2(0.0, 0.0);
    uint offset = attributeBitOffset(row5, vertex) + 2u * ((row1.w >> 24u) & 15u);
    if ((row5.y & (1u << 22u)) != 0u) offset += ((row1.w >> 28u) & 15u) + 1u;
    if ((row5.y & (1u << 27u)) != 0u)
        for (uint channel = 0u; channel < 4u; ++channel) offset += (row0.w >> (channel * 4u)) & 15u;
    offset += (row5.z >> (texCoordIndex * 8u)) & 255u;
    const uint infoBase = pageBase + ((row5.y & 0x3FFFFFu) >> 2u) + texCoordIndex * 2u;
    const uint infoX = PagePool[infoBase];
    const uint infoY = PagePool[infoBase + 1u];
    const uint bitsX = infoX & 31u;
    const uint bitsY = infoY & 31u;
    const uint base = attributeBase(pageBase, row5);
    return float2(decodeTexCoordValue((infoX >> 5u) + readPageBits(base, offset, bitsX)),
                  decodeTexCoordValue((infoY >> 5u) + readPageBits(base, offset + bitsX, bitsY)));
}
