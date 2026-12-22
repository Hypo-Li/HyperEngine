#include "Mesh.h"
#include "../Context.h"

#include <RenderBase/RenderFrontend.h>
#include <RenderBase/Proxy/GeometryProxy.h>

#include <Core/Common/Compressor.h>
#include <Core/Common/DerivedDataCache.h>
#include <Core/Common/Float16.h>
#include <Core/Common/LogSystem.h>
#include <Platform/Platform.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>

namespace hyp
{
    template <> Type* Reflection::createType<VertexAttributeType>()
    {
        auto e = new TEnumeration<VertexAttributeType>("VertexAttributeType");
        e->addValue("Position", VertexAttributeType::Position);
        e->addValue("Normal", VertexAttributeType::Normal);
        e->addValue("Tangent", VertexAttributeType::Tangent);
        e->addValue("Color", VertexAttributeType::Color);
        e->addValue("TexCoord", VertexAttributeType::TexCoord);
        e->addValue("Bone", VertexAttributeType::Bone);
        e->addValue("Weight", VertexAttributeType::Weight);
        return e;
    }

    template <> Type* Reflection::createType<VertexAttribute>()
    {
        auto s = new TStructure<VertexAttribute>("VertexAttribute");
        s->addProperty("Type", &VertexAttribute::type);
        s->addProperty("Stride", &VertexAttribute::stride);
        return s;
    }

    template <> Type* Reflection::createType<IndexType>()
    {
        auto e = new TEnumeration<IndexType>("IndexType");
        e->addValue("Uint16", IndexType::Uint16);
        e->addValue("Uint32", IndexType::Uint32);
        return e;
    }

    REGISTER_CLASS(Mesh)

    namespace
    {
        constexpr uint32_t kLODDerivedDataVersion = 1;

        VertexAttributeMask computeAttributeMask(const std::vector<VertexAttribute>& vertexAttributes) noexcept
        {
            VertexAttributeMask mask = VertexAttributeMask::None;
            uint32_t texCoordCount = 0;
            uint32_t boneGroupCount = 0;
            for (const VertexAttribute& attribute : vertexAttributes)
            {
                switch (attribute.type)
                {
                case VertexAttributeType::Position:
                    mask |= VertexAttributeMask::Position;
                    break;
                case VertexAttributeType::Normal:
                    mask |= VertexAttributeMask::Normal;
                    break;
                case VertexAttributeType::Tangent:
                    mask |= VertexAttributeMask::Tangent;
                    break;
                case VertexAttributeType::Color:
                    mask |= VertexAttributeMask::Color;
                    break;
                case VertexAttributeType::TexCoord:
                    if (texCoordCount < kMaxTexCoordCount)
                        mask |= VertexAttributeMask(uint32_t(VertexAttributeMask::TexCoord0) << texCoordCount++);
                    break;
                case VertexAttributeType::Bone:
                    if (boneGroupCount < 2)
                        mask |= VertexAttributeMask(uint32_t(VertexAttributeMask::Bone_Weight0) << boneGroupCount++);
                    break;
                case VertexAttributeType::Weight:
                    break;
                }
            }
            return mask;
        }

        void appendU32(std::vector<uint8_t>& blob, uint32_t value)
        {
            const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&value);
            blob.insert(blob.end(), bytes, bytes + sizeof(value));
        }

        void appendBytes(std::vector<uint8_t>& blob, const std::vector<uint8_t>& data)
        {
            appendU32(blob, static_cast<uint32_t>(data.size()));
            blob.insert(blob.end(), data.begin(), data.end());
        }

        class BlobReader
        {
        public:
            explicit BlobReader(std::span<const uint8_t> blob) noexcept : mBlob(blob)
            {
            }

            bool readU32(uint32_t& outValue) noexcept
            {
                if (mOffset + sizeof(uint32_t) > mBlob.size())
                    return false;
                std::memcpy(&outValue, mBlob.data() + mOffset, sizeof(uint32_t));
                mOffset += sizeof(uint32_t);
                return true;
            }

            bool readBytes(std::vector<uint8_t>& outData)
            {
                uint32_t size;
                if (!readU32(size) || mOffset + size > mBlob.size())
                    return false;
                outData.assign(mBlob.begin() + mOffset, mBlob.begin() + mOffset + size);
                mOffset += size;
                return true;
            }

        private:
            std::span<const uint8_t> mBlob;
            size_t mOffset = 0;
        };

        size_t computeVertexByteCount(VertexAttributeMask attributeMask, VertexEncoding encoding, uint32_t vertexCount)
        {
            size_t byteCount = 0;
            for (const VertexStream& stream : getVertexStreams(attributeMask, encoding))
                byteCount += static_cast<size_t>(stream.stride) * vertexCount;
            return byteCount;
        }

        struct MeshLODBakeResult
        {
            struct LOD
            {
                VertexEncoding vertexEncoding;
                IndexType indexType = IndexType::Uint16;
                std::vector<uint8_t> data;
            };

            std::vector<LOD> lods;
        };

        template <typename T>
        void writeValue(std::vector<uint8_t>& buffer, size_t offset, T value)
        {
            std::memcpy(buffer.data() + offset, &value, sizeof(T));
        }

        template <typename Int, int Max>
        Int quantizeSnorm(float value) noexcept
        {
            return static_cast<Int>(std::lround(std::clamp(value, -1.0f, 1.0f) * static_cast<float>(Max)));
        }

        template <typename UInt, int Max>
        UInt quantizeUnorm(float value) noexcept
        {
            return static_cast<UInt>(std::lround(std::clamp(value, 0.0f, 1.0f) * static_cast<float>(Max)));
        }

        template <typename Int, int Max>
        void writeSnorm4(std::vector<uint8_t>& buffer, size_t offset, float x, float y, float z, float w)
        {
            const Int values[4] = {
                quantizeSnorm<Int, Max>(x), quantizeSnorm<Int, Max>(y), quantizeSnorm<Int, Max>(z), quantizeSnorm<Int, Max>(w)
            };
            std::memcpy(buffer.data() + offset, values, sizeof(values));
        }

        template <typename UInt, int Max>
        void writeUnorm4(std::vector<uint8_t>& buffer, size_t offset, const float4& value)
        {
            const UInt values[4] = {
                quantizeUnorm<UInt, Max>(value.x), quantizeUnorm<UInt, Max>(value.y), quantizeUnorm<UInt, Max>(value.z), quantizeUnorm<UInt, Max>(value.w)
            };
            std::memcpy(buffer.data() + offset, values, sizeof(values));
        }

        template <typename UInt, int Max>
        void writeSkinWeights4(std::vector<uint8_t>& buffer, size_t offset, const float4& weights)
        {
            float scaled[4];
            UInt quantized[4];
            float scaledSum = 0.0f;
            int quantizedSum = 0;
            for (int i = 0; i < 4; ++i)
            {
                scaled[i] = std::clamp(weights[i], 0.0f, 1.0f) * static_cast<float>(Max);
                quantized[i] = static_cast<UInt>(std::floor(scaled[i]));
                scaledSum += scaled[i];
                quantizedSum += quantized[i];
            }

            int remainder = std::min(static_cast<int>(std::lround(scaledSum)), Max) - quantizedSum;
            int order[4] = { 0, 1, 2, 3 };
            std::sort(order, order + 4, [&](int a, int b)
            {
                return (scaled[a] - quantized[a]) > (scaled[b] - quantized[b]);
            });
            for (int i = 0; i < 4 && remainder > 0; ++i, --remainder)
                ++quantized[order[i]];

            std::memcpy(buffer.data() + offset, quantized, sizeof(quantized));
        }

        template <typename T>
        std::span<const T> findSourceAttribute(const Mesh::LOD& lod, std::span<const uint8_t> sourceBytes, VertexAttributeType type, uint32_t occurrence)
        {
            size_t offset = 0;
            for (const VertexAttribute& attribute : lod.source.vertexAttributes)
            {
                const size_t byteCount = static_cast<size_t>(attribute.stride) * lod.vertexCount;
                if (attribute.type == type)
                {
                    if (occurrence == 0)
                        return std::span<const T>(reinterpret_cast<const T*>(sourceBytes.data() + offset), byteCount / sizeof(T));
                    --occurrence;
                }
                offset += byteCount;
            }
            return {};
        }

        void writeStream(
            const Mesh::LOD& lod,
            std::span<const uint8_t> sourceBytes,
            const VertexStream& stream,
            std::vector<uint8_t>& out,
            size_t streamOffset,
            VertexEncoding encoding)
        {
            const uint32_t vertexCount = lod.vertexCount;
            const size_t stride = stream.stride;

            switch (stream.attribute)
            {
            case VertexAttributeMask::Position:
            {
                std::span<const float3> positions = findSourceAttribute<float3>(lod, sourceBytes, VertexAttributeType::Position, 0);
                std::memcpy(out.data() + streamOffset, positions.data(), positions.size() * sizeof(float3));
                break;
            }
            case VertexAttributeMask::Normal:
            {
                std::span<const float3> normals = findSourceAttribute<float3>(lod, sourceBytes, VertexAttributeType::Normal, 0);
                for (uint32_t i = 0; i < vertexCount; ++i)
                {
                    if (encoding.highPrecisionTangentBasis)
                        writeSnorm4<int16_t, 32767>(out, streamOffset + i * stride, normals[i].x, normals[i].y, normals[i].z, 0.0f);
                    else
                        writeSnorm4<int8_t, 127>(out, streamOffset + i * stride, normals[i].x, normals[i].y, normals[i].z, 0.0f);
                }
                break;
            }
            case VertexAttributeMask::Tangent:
            {
                std::span<const float4> tangents = findSourceAttribute<float4>(lod, sourceBytes, VertexAttributeType::Tangent, 0);
                for (uint32_t i = 0; i < vertexCount; ++i)
                {
                    const float handedness = tangents[i].w < 0.0f ? -1.0f : 1.0f;
                    if (encoding.highPrecisionTangentBasis)
                        writeSnorm4<int16_t, 32767>(out, streamOffset + i * stride, tangents[i].x, tangents[i].y, tangents[i].z, handedness);
                    else
                        writeSnorm4<int8_t, 127>(out, streamOffset + i * stride, tangents[i].x, tangents[i].y, tangents[i].z, handedness);
                }
                break;
            }
            case VertexAttributeMask::Color:
            {
                std::span<const float4> colors = findSourceAttribute<float4>(lod, sourceBytes, VertexAttributeType::Color, 0);
                for (uint32_t i = 0; i < vertexCount; ++i)
                    writeUnorm4<uint8_t, 255>(out, streamOffset + i * stride, colors[i]);
                break;
            }
            case VertexAttributeMask::TexCoord0:
            case VertexAttributeMask::TexCoord1:
            case VertexAttributeMask::TexCoord2:
            case VertexAttributeMask::TexCoord3:
            {
                const uint32_t texCoordIndex = static_cast<uint32_t>(std::countr_zero(static_cast<uint32_t>(stream.attribute)) - std::countr_zero(static_cast<uint32_t>(VertexAttributeMask::TexCoord0)));
                std::span<const float2> texCoords = findSourceAttribute<float2>(lod, sourceBytes, VertexAttributeType::TexCoord, texCoordIndex);
                for (uint32_t i = 0; i < vertexCount; ++i)
                {
                    if (encoding.fullPrecisionUV)
                    {
                        writeValue(out, streamOffset + i * stride, texCoords[i]);
                    }
                    else
                    {
                        const uint16_t halves[2] = { float32ToFloat16(texCoords[i].x), float32ToFloat16(texCoords[i].y) };
                        std::memcpy(out.data() + streamOffset + i * stride, halves, sizeof(halves));
                    }
                }
                break;
            }
            case VertexAttributeMask::Bone_Weight0:
            case VertexAttributeMask::Bone_Weight1:
            {
                const uint32_t group = stream.attribute == VertexAttributeMask::Bone_Weight0 ? 0u : 1u;
                if (stream.streamIndex == 0)
                {
                    std::span<const uint4> boneIndices = findSourceAttribute<uint4>(lod, sourceBytes, VertexAttributeType::Bone, group);
                    for (uint32_t i = 0; i < vertexCount; ++i)
                    {
                        if (encoding.boneIndex16)
                        {
                            const uint16_t values[4] = {
                                static_cast<uint16_t>(boneIndices[i].x), static_cast<uint16_t>(boneIndices[i].y),
                                static_cast<uint16_t>(boneIndices[i].z), static_cast<uint16_t>(boneIndices[i].w)
                            };
                            std::memcpy(out.data() + streamOffset + i * stride, values, sizeof(values));
                        }
                        else
                        {
                            const uint8_t values[4] = {
                                static_cast<uint8_t>(boneIndices[i].x), static_cast<uint8_t>(boneIndices[i].y),
                                static_cast<uint8_t>(boneIndices[i].z), static_cast<uint8_t>(boneIndices[i].w)
                            };
                            std::memcpy(out.data() + streamOffset + i * stride, values, sizeof(values));
                        }
                    }
                }
                else
                {
                    std::span<const float4> boneWeights = findSourceAttribute<float4>(lod, sourceBytes, VertexAttributeType::Weight, group);
                    for (uint32_t i = 0; i < vertexCount; ++i)
                    {
                        if (encoding.highPrecisionSkinWeights)
                            writeSkinWeights4<uint16_t, 65535>(out, streamOffset + i * stride, boneWeights[i]);
                        else
                            writeSkinWeights4<uint8_t, 255>(out, streamOffset + i * stride, boneWeights[i]);
                    }
                }
                break;
            }
            default:
                break;
            }
        }

        MeshLODBakeResult::LOD bakeMeshLOD(const Mesh::LOD& lod, std::span<const uint8_t> sourceBytes)
        {
            const VertexAttributeMask attributeMask = lod.source.getAttributeMask();
            const Mesh::VertexPrecision& precision = lod.source.vertexPrecision;

            MeshLODBakeResult::LOD result;
            result.indexType = lod.vertexCount <= std::numeric_limits<uint16_t>::max() + 1u ? IndexType::Uint16 : IndexType::Uint32;
            result.vertexEncoding.highPrecisionTangentBasis = precision.highPrecisionTangentBasis;
            result.vertexEncoding.fullPrecisionUV = precision.fullPrecisionUV;
            result.vertexEncoding.highPrecisionSkinWeights = precision.highPrecisionSkinWeights;

            for (uint32_t group = 0; group < 2; ++group)
            {
                for (const uint4& boneIndex : findSourceAttribute<uint4>(lod, sourceBytes, VertexAttributeType::Bone, group))
                    result.vertexEncoding.boneIndex16 |= std::max({ boneIndex.x, boneIndex.y, boneIndex.z, boneIndex.w }) > std::numeric_limits<uint8_t>::max();
            }

            const std::vector<VertexStream> streams = getVertexStreams(attributeMask, result.vertexEncoding);
            size_t vertexByteCount = 0;
            for (const VertexStream& stream : streams)
                vertexByteCount += static_cast<size_t>(stream.stride) * lod.vertexCount;

            size_t sourceVertexByteCount = 0;
            for (const VertexAttribute& attribute : lod.source.vertexAttributes)
                sourceVertexByteCount += static_cast<size_t>(attribute.stride) * lod.vertexCount;
            const std::span<const uint32_t> indices(reinterpret_cast<const uint32_t*>(sourceBytes.data() + sourceVertexByteCount), lod.indexCount);

            const size_t indexByteSize = result.indexType == IndexType::Uint32 ? sizeof(uint32_t) : sizeof(uint16_t);
            result.data.resize(vertexByteCount + indices.size() * indexByteSize);

            size_t streamOffset = 0;
            for (const VertexStream& stream : streams)
            {
                writeStream(lod, sourceBytes, stream, result.data, streamOffset, result.vertexEncoding);
                streamOffset += static_cast<size_t>(stream.stride) * lod.vertexCount;
            }

            if (result.indexType == IndexType::Uint32)
            {
                std::memcpy(result.data.data() + vertexByteCount, indices.data(), indices.size() * sizeof(uint32_t));
            }
            else
            {
                uint16_t* dst = reinterpret_cast<uint16_t*>(result.data.data() + vertexByteCount);
                for (size_t i = 0; i < indices.size(); ++i)
                    dst[i] = static_cast<uint16_t>(indices[i]);
            }

            return result;
        }

        MeshLODBakeResult bakeLODs(std::vector<Mesh::LOD>& lods)
        {
            MeshLODBakeResult result;
            result.lods.reserve(lods.size());
            for (Mesh::LOD& lod : lods)
            {
                const bool wasLoaded = lod.source.data.isLoaded();
                lod.source.data.load();
                const std::vector<uint8_t> sourceBytes = Compressor::decompress(lod.source.data.getData());
                if (!wasLoaded)
                    lod.source.data.unload();
                result.lods.push_back(bakeMeshLOD(lod, sourceBytes));
            }
            return result;
        }

        std::vector<uint8_t> packBakeResult(const MeshLODBakeResult& result)
        {
            std::vector<uint8_t> blob;
            appendU32(blob, static_cast<uint32_t>(result.lods.size()));
            for (const MeshLODBakeResult::LOD& lod : result.lods)
            {
                appendU32(blob, lod.vertexEncoding.toBits());
                appendU32(blob, static_cast<uint32_t>(lod.indexType));
                appendBytes(blob, lod.data);
            }
            return blob;
        }

        bool unpackBakeResult(std::span<const uint8_t> blob, size_t expectedLODCount, MeshLODBakeResult& outResult)
        {
            BlobReader reader(blob);
            uint32_t lodCount;
            if (!reader.readU32(lodCount) || lodCount != expectedLODCount)
                return false;

            outResult.lods.clear();
            outResult.lods.resize(lodCount);
            for (MeshLODBakeResult::LOD& lod : outResult.lods)
            {
                uint32_t encodingBits;
                uint32_t indexType;
                if (!reader.readU32(encodingBits) || !reader.readU32(indexType) || !reader.readBytes(lod.data))
                    return false;

                lod.vertexEncoding = VertexEncoding::fromBits(encodingBits);
                lod.indexType = static_cast<IndexType>(indexType);
            }
            return true;
        }

        void applyBakeResult(std::vector<Mesh::LOD>& lods, MeshLODBakeResult&& result)
        {
            assert(result.lods.size() == lods.size());
            for (size_t i = 0; i < lods.size(); ++i)
            {
                Mesh::BakedData& baked = lods[i].baked;
                baked.vertexAttributeMask = computeAttributeMask(lods[i].source.vertexAttributes);
                baked.vertexEncoding = result.lods[i].vertexEncoding;
                baked.indexType = result.lods[i].indexType;
                baked.data.setData(std::move(result.lods[i].data));
            }
        }

        uint128_t computeLODCacheKey(const std::vector<Mesh::LOD>& lods) noexcept
        {
            uint128_t key = Hash::compute(&kLODDerivedDataVersion, sizeof(kLODDerivedDataVersion), Hash::Algorithm128::xxHash);
            Hash::combine(key, static_cast<uint32_t>(lods.size()));
            for (const Mesh::LOD& lod : lods)
            {
                Hash::combine(key, lod.source.contentHash);
                Hash::combine(key, lod.source.vertexPrecision.highPrecisionTangentBasis);
                Hash::combine(key, lod.source.vertexPrecision.fullPrecisionUV);
                Hash::combine(key, lod.source.vertexPrecision.highPrecisionSkinWeights);
            }
            return key;
        }

        bool isBakedUsable(const Mesh::LOD& lod)
        {
            if (!lod.baked.data.isLoaded() || lod.vertexCount == 0)
                return false;

            const size_t indexByteSize = lod.baked.indexType == IndexType::Uint32 ? sizeof(uint32_t) : sizeof(uint16_t);
            const size_t requiredBytes = computeVertexByteCount(lod.baked.vertexAttributeMask, lod.baked.vertexEncoding, lod.vertexCount)
                + static_cast<size_t>(lod.indexCount) * indexByteSize;
            return lod.baked.data.getData().size() >= requiredBytes;
        }

        template <typename Int, int Max>
        float decodeSnorm(const uint8_t* src, uint32_t component) noexcept
        {
            Int value;
            std::memcpy(&value, src + component * sizeof(Int), sizeof(Int));
            return std::max(static_cast<float>(value) / static_cast<float>(Max), -1.0f);
        }

        float4 decodeSnorm4(const uint8_t* src, bool highPrecision) noexcept
        {
            if (highPrecision)
                return float4(decodeSnorm<int16_t, 32767>(src, 0), decodeSnorm<int16_t, 32767>(src, 1), decodeSnorm<int16_t, 32767>(src, 2), decodeSnorm<int16_t, 32767>(src, 3));
            return float4(decodeSnorm<int8_t, 127>(src, 0), decodeSnorm<int8_t, 127>(src, 1), decodeSnorm<int8_t, 127>(src, 2), decodeSnorm<int8_t, 127>(src, 3));
        }

        float4 decodeUnorm4(const uint8_t* src) noexcept
        {
            return float4(static_cast<float>(src[0]), static_cast<float>(src[1]), static_cast<float>(src[2]), static_cast<float>(src[3])) / 255.0f;
        }

        float2 decodeTexCoord(const uint8_t* src, bool fullPrecision) noexcept
        {
            if (fullPrecision)
            {
                float2 value;
                std::memcpy(&value, src, sizeof(value));
                return value;
            }

            uint16_t halves[2];
            std::memcpy(halves, src, sizeof(halves));
            return float2(float16ToFloat32(halves[0]), float16ToFloat32(halves[1]));
        }

        template <typename T, typename Decode>
        std::span<const T> readAttribute(
            const Mesh::LOD& lod,
            uint32_t lodLevel,
            std::span<const uint8_t> sourceBytes,
            VertexAttributeType sourceType,
            uint32_t occurrence,
            VertexAttributeMask bakedAttribute,
            std::vector<T>& cache,
            Decode decode)
        {
            if (!sourceBytes.empty())
            {
                const std::span<const T> attribute = findSourceAttribute<T>(lod, sourceBytes, sourceType, occurrence);
                return attribute.size() == lod.vertexCount ? attribute : std::span<const T>{};
            }

            if (!cache.empty())
                return cache;

            if (!isBakedUsable(lod))
            {
                LOG_WARN("Mesh LOD {} has neither usable source data nor usable baked data", lodLevel);
                return {};
            }
            if (!enumHasAnyFlags(lod.baked.vertexAttributeMask, bakedAttribute))
                return {};

            const std::span<const uint8_t> bakedBytes = lod.baked.data.getData();
            size_t streamOffset = 0;
            for (const VertexStream& stream : getVertexStreams(lod.baked.vertexAttributeMask, lod.baked.vertexEncoding))
            {
                if (stream.attribute == bakedAttribute && stream.streamIndex == 0)
                {
                    cache.resize(lod.vertexCount);
                    for (uint32_t i = 0; i < lod.vertexCount; ++i)
                        cache[i] = decode(bakedBytes.data() + streamOffset + static_cast<size_t>(i) * stream.stride, lod.baked.vertexEncoding);
                    return cache;
                }
                streamOffset += static_cast<size_t>(stream.stride) * lod.vertexCount;
            }
            return {};
        }
    }

    Mesh::~Mesh() noexcept
    {
        invalidateGeometryProxies();
    }

    void Mesh::postLoad()
    {
        mBoundDirty = mBounds.getSphereRadius() < 0.0f && hasSourceData();
    }

    void Mesh::preSave()
    {
        if (mBoundDirty)
            updateBound();
    }

    void Mesh::assignLOD(LOD& lod, LODDesc&& desc)
    {
        assert(desc.vertexCount > 0 && desc.indices.size() % 3 == 0);

        size_t expectedVertexBytes = 0;
        for (const VertexAttribute& attribute : desc.vertexAttributes)
            expectedVertexBytes += static_cast<size_t>(attribute.stride) * desc.vertexCount;
        assert(desc.vertexData.size() == expectedVertexBytes);

        uint128_t contentHash = Hash::compute(desc.vertexData.data(), desc.vertexData.size(), Hash::Algorithm128::xxHash);
        Hash::combine(contentHash, Hash::compute(desc.indices.data(), desc.indices.size() * sizeof(uint32_t), Hash::Algorithm128::xxHash));
        Hash::combine(contentHash, desc.vertexCount);
        for (const VertexAttribute& attribute : desc.vertexAttributes)
        {
            Hash::combine(contentHash, attribute.type);
            Hash::combine(contentHash, attribute.stride);
        }
        for (const Section& section : desc.sections)
        {
            assert(section.materialIndex < mMaterials.size());
            assert(section.firstIndex + section.indexCount <= desc.indices.size());
            Hash::combine(contentHash, section.firstIndex);
            Hash::combine(contentHash, section.indexCount);
        }

        lod.vertexCount = desc.vertexCount;
        lod.indexCount = static_cast<uint32_t>(desc.indices.size());
        lod.sections = std::move(desc.sections);
        lod.minScreenPercentage = desc.minScreenPercentage;
        lod.source.vertexAttributes = std::move(desc.vertexAttributes);
        lod.source.vertexPrecision = desc.vertexPrecision;
        const uint8_t* indexBytes = reinterpret_cast<const uint8_t*>(desc.indices.data());
        std::vector<uint8_t> bytes = std::move(desc.vertexData);
        bytes.insert(bytes.end(), indexBytes, indexBytes + desc.indices.size() * sizeof(uint32_t));
        lod.source.data.setData(Compressor::compress(bytes));
        lod.source.contentHash = contentHash;
    }

    VertexAttributeMask Mesh::SourceData::getAttributeMask() const noexcept
    {
        return computeAttributeMask(vertexAttributes);
    }

    uint32_t Mesh::addLOD(LODDesc&& desc)
    {
        const uint32_t lodLevel = static_cast<uint32_t>(mLODs.size());
        mLODs.emplace_back();
        assignLOD(mLODs.back(), std::move(desc));

        if (lodLevel == 0)
            dirtyBound();
        invalidateGeometryProxies();
        notifyGeometryChanged();
        return lodLevel;
    }

    bool Mesh::setLOD(uint32_t lodLevel, LODDesc&& desc)
    {
        if (lodLevel >= mLODs.size())
            return false;

        mLODs[lodLevel] = LOD{};
        assignLOD(mLODs[lodLevel], std::move(desc));

        if (lodLevel == 0)
            dirtyBound();
        invalidateGeometryProxies();
        notifyGeometryChanged();
        return true;
    }

    void Mesh::invalidateGeometryProxies() noexcept
    {
        for (GeometryProxyHandle& geometryProxy : mLODGeometryProxies)
        {
            if (geometryProxy.isValid())
            {
                destroyGeometryProxy(geometryProxy);
                Context::get().getRenderFrontend().freeProxyHandle(geometryProxy);
                geometryProxy.reset();
            }
        }
        mLODGeometryProxies.clear();
    }

    GeometryProxyHandle Mesh::getOrCreateGeometryProxy(uint32_t lodLevel)
    {
        assert(lodLevel < mLODs.size());
        mLODGeometryProxies.resize(mLODs.size());
        auto& renderFrontend = Context::get().getRenderFrontend();
        if (!mLODGeometryProxies[lodLevel].isValid())
        {
            const bool wasResident = areLODsResident();
            ensureLODs();
            if (!areLODsResident())
            {
                LOG_ERROR("Mesh::getOrCreateGeometryProxy(): LOD {} has no vertex data and could not be baked", lodLevel);
                return GeometryProxyHandle{};
            }

            mLODGeometryProxies[lodLevel] = renderFrontend.allocateProxyHandle<ProxyType::Geometry>();
            createGeometryProxy(mLODGeometryProxies[lodLevel], lodLevel);
            if (!wasResident)
                releaseLODs();
        }

        return mLODGeometryProxies[lodLevel];
    }

    uint32_t Mesh::addMaterialSlot(Material* material)
    {
        assert(material);
        uint32_t slotIndex = static_cast<uint32_t>(mMaterials.size());
        mMaterials.emplace_back(material);
        notifyMaterialsChanged();
        return slotIndex;
    }

    void Mesh::setMaterialSlot(uint32_t slotIndex, Material* material)
    {
        assert(slotIndex < mMaterials.size());
        if (!material)
        {
            for (const LOD& lod : mLODs)
                for (const Section& section : lod.sections)
                    assert(section.materialIndex != slotIndex && "setMaterialSlot(): can't clear a slot still referenced by a Section");
        }
        mMaterials[slotIndex] = material;
        notifyMaterialsChanged();
    }

    void Mesh::addMaterialListener(IMeshMaterialListener* listener)
    {
        assert(std::find(mMaterialListeners.begin(), mMaterialListeners.end(), listener) == mMaterialListeners.end());
        mMaterialListeners.push_back(listener);
    }

    void Mesh::removeMaterialListener(IMeshMaterialListener* listener)
    {
        auto it = std::find(mMaterialListeners.begin(), mMaterialListeners.end(), listener);
        assert(it != mMaterialListeners.end());
        mMaterialListeners.erase(it);
    }

    void Mesh::addGeometryListener(IMeshGeometryListener* listener)
    {
        assert(std::find(mGeometryListeners.begin(), mGeometryListeners.end(), listener) == mGeometryListeners.end());
        mGeometryListeners.push_back(listener);
    }

    void Mesh::removeGeometryListener(IMeshGeometryListener* listener)
    {
        auto it = std::find(mGeometryListeners.begin(), mGeometryListeners.end(), listener);
        assert(it != mGeometryListeners.end());
        mGeometryListeners.erase(it);
    }

    void Mesh::notifyMaterialsChanged()
    {
        for (IMeshMaterialListener* listener : mMaterialListeners)
            listener->onMeshMaterialsChanged();
    }

    void Mesh::notifyGeometryChanged(GeometryChangeFlags flags)
    {
        const bool geometryChanged = enumHasAnyFlags(flags, GeometryChangeFlags::Geometry);
        const bool wasResident = geometryChanged ? areLODsResident() : false;
        if (geometryChanged)
            ensureLODs();
        for (IMeshGeometryListener* listener : mGeometryListeners)
            listener->onMeshGeometryChanged(flags);
        if (geometryChanged && !wasResident)
            releaseLODs();
    }

    const BoxSphereBoundsf& Mesh::getOrUpdateBounds() noexcept
    {
        if (mBoundDirty)
            updateBound();
        return mBounds;
    }

    std::span<const uint8_t> Mesh::LODDataView::getSourceBytes() const
    {
        if (mSourceResolved)
            return mSourceBytes;
        mSourceResolved = true;

        LOD& lod = mMesh->mLODs[mLODLevel];
        if (lod.source.data.getSize() == 0)
            return {};

        size_t expectedByteCount = static_cast<size_t>(lod.indexCount) * sizeof(uint32_t);
        for (const VertexAttribute& attribute : lod.source.vertexAttributes)
            expectedByteCount += static_cast<size_t>(attribute.stride) * lod.vertexCount;

        const bool wasLoaded = lod.source.data.isLoaded();
        lod.source.data.load();
        const std::span<const uint8_t> compressed = lod.source.data.getData();
        if (compressed.size() >= 2)
        {
            std::vector<uint8_t> bytes = Compressor::decompress(compressed);
            if (bytes.size() >= expectedByteCount)
                mSourceBytes = std::move(bytes);
            else
                LOG_ERROR("Mesh LOD {} source data is smaller than its layout requires ({} < {})", mLODLevel, bytes.size(), expectedByteCount);
        }
        else
        {
            LOG_ERROR("Mesh LOD {} source data is not a valid compressed blob", mLODLevel);
        }
        if (!wasLoaded)
            lod.source.data.unload();
        return mSourceBytes;
    }

    std::span<const float3> Mesh::LODDataView::getPositions() const noexcept
    {
        const LOD& lod = mMesh->mLODs[mLODLevel];
        if (!lod.baked.data.isLoaded()
            || !enumHasAnyFlags(lod.baked.vertexAttributeMask, VertexAttributeMask::Position)
            || lod.baked.data.getData().size() < static_cast<size_t>(lod.vertexCount) * sizeof(float3))
        {
            return {};
        }
        return std::span<const float3>(reinterpret_cast<const float3*>(lod.baked.data.getData().data()), lod.vertexCount);
    }

    std::span<const float3> Mesh::LODDataView::getNormals() const
    {
        return readAttribute<float3>(
            mMesh->mLODs[mLODLevel], mLODLevel, getSourceBytes(), VertexAttributeType::Normal, 0, VertexAttributeMask::Normal, mNormalsCache,
            [](const uint8_t* src, const VertexEncoding& encoding)
            {
                const float4 value = decodeSnorm4(src, encoding.highPrecisionTangentBasis);
                return float3(value.x, value.y, value.z);
            });
    }

    std::span<const float4> Mesh::LODDataView::getTangents() const
    {
        return readAttribute<float4>(
            mMesh->mLODs[mLODLevel], mLODLevel, getSourceBytes(), VertexAttributeType::Tangent, 0, VertexAttributeMask::Tangent, mTangentsCache,
            [](const uint8_t* src, const VertexEncoding& encoding)
            {
                return decodeSnorm4(src, encoding.highPrecisionTangentBasis);
            });
    }

    std::span<const float4> Mesh::LODDataView::getColors() const
    {
        return readAttribute<float4>(
            mMesh->mLODs[mLODLevel], mLODLevel, getSourceBytes(), VertexAttributeType::Color, 0, VertexAttributeMask::Color, mColorsCache,
            [](const uint8_t* src, const VertexEncoding&)
            {
                return decodeUnorm4(src);
            });
    }

    std::span<const float2> Mesh::LODDataView::getTexCoords(uint32_t texCoordIndex) const
    {
        if (texCoordIndex >= kMaxTexCoordCount)
            return {};

        return readAttribute<float2>(
            mMesh->mLODs[mLODLevel], mLODLevel, getSourceBytes(), VertexAttributeType::TexCoord, texCoordIndex,
            VertexAttributeMask(uint32_t(VertexAttributeMask::TexCoord0) << texCoordIndex), mTexCoordsCache[texCoordIndex],
            [](const uint8_t* src, const VertexEncoding& encoding)
            {
                return decodeTexCoord(src, encoding.fullPrecisionUV);
            });
    }

    std::span<const uint32_t> Mesh::LODDataView::getIndices() const
    {
        if (!mIndicesCache.empty())
            return mIndicesCache;

        const LOD& lod = mMesh->mLODs[mLODLevel];
        if (!isBakedUsable(lod))
            return {};

        const size_t indexByteOffset = computeVertexByteCount(lod.baked.vertexAttributeMask, lod.baked.vertexEncoding, lod.vertexCount);
        std::span<const uint8_t> rawData = lod.baked.data.getData().subspan(indexByteOffset);
        mIndicesCache.resize(lod.indexCount);
        if (lod.baked.indexType == IndexType::Uint32)
        {
            const uint32_t* src = reinterpret_cast<const uint32_t*>(rawData.data());
            std::copy(src, src + lod.indexCount, mIndicesCache.begin());
        }
        else
        {
            const uint16_t* src = reinterpret_cast<const uint16_t*>(rawData.data());
            std::copy(src, src + lod.indexCount, mIndicesCache.begin());
        }
        return mIndicesCache;
    }

    void Mesh::updateBound() noexcept
    {
        assert(mBoundDirty);

        if (!hasSourceData())
        {
            mBoundDirty = false;
            return;
        }

        accessLODData(0, [this](const LODDataView& lodData)
        {
            std::span<const float3> positions = lodData.getPositions();
            std::span<const uint32_t> indices = lodData.getIndices();
            if (indices.empty())
            {
                mBounds = BoxSphereBoundsf{};
                return;
            }

            float3 min{ std::numeric_limits<float>::max() };
            float3 max{ -std::numeric_limits<float>::max() };
            for (uint32_t index : indices)
            {
                min = glm::min(min, positions[index]);
                max = glm::max(max, positions[index]);
            }
            const float3 center = Boxf(min, max).getCenter();
            float3 extent = glm::max(center - min, max - center);
            for (int axis = 0; axis < 3; ++axis)
                extent[axis] = std::nextafter(extent[axis], std::numeric_limits<float>::infinity());
            float radius = 0.0f;
            for (uint32_t index : indices)
                radius = std::max(radius, Math::length(positions[index] - center));
            radius = std::nextafter(radius, std::numeric_limits<float>::infinity());
            mBounds = BoxSphereBoundsf(center, extent, radius);
        });

        mBoundDirty = false;
    }

    bool Mesh::hasSourceData() const noexcept
    {
        return !mLODs.empty() && mLODs[0].source.data.getSize() > 0;
    }

    bool Mesh::areLODsResident() const noexcept
    {
        for (const LOD& lod : mLODs)
        {
            if (!lod.baked.data.isLoaded() || lod.baked.data.getSize() == 0)
                return false;
        }
        return true;
    }

    void Mesh::ensureLODs()
    {
        if (areLODsResident())
            return;

        if (!hasSourceData())
        {
            for (LOD& lod : mLODs)
                lod.baked.data.load();
            return;
        }

        const uint128_t cacheKey = computeLODCacheKey(mLODs);
        DerivedDataCache lodCache(Platform::getExecutableDir() / "Caches", "MeshLODs", true);

        MeshLODBakeResult result;
        std::optional<std::vector<uint8_t>> cached = lodCache.tryLoad(cacheKey);
        if (cached && unpackBakeResult(*cached, mLODs.size(), result))
        {
            applyBakeResult(mLODs, std::move(result));
            return;
        }

        result = bakeLODs(mLODs);
        lodCache.save(cacheKey, packBakeResult(result));
        applyBakeResult(mLODs, std::move(result));
    }

    void Mesh::releaseLODs()
    {
        const bool hasSource = hasSourceData();
        for (LOD& lod : mLODs)
        {
            if (hasSource)
                lod.baked.data = BulkData();
            else
                lod.baked.data.unload();
        }
    }

    void Mesh::createGeometryProxy(GeometryProxyHandle handle, uint32_t lodLevel)
    {
        const LOD& lod = mLODs[lodLevel];
        const BakedData& baked = lod.baked;

        std::vector<uint64_t> vertexBindingOffsets;
        uint64_t offset = 0;
        for (const VertexStream& stream : getVertexStreams(baked.vertexAttributeMask, baked.vertexEncoding))
        {
            vertexBindingOffsets.push_back(offset);
            offset += static_cast<uint64_t>(stream.stride) * lod.vertexCount;
        }

        std::vector<GeometryProxy::Section> sections;
        sections.reserve(lod.sections.size());
        for (const Section& section : lod.sections)
            sections.push_back({ section.firstIndex, section.indexCount, 0 });

        std::span<const uint8_t> bytes = baked.data.getData();
        std::vector<uint8_t> vertexData(bytes.begin(), bytes.begin() + offset);
        std::vector<uint8_t> indexData(bytes.begin() + offset, bytes.end());

        Context::get().getRenderFrontend().enqueueLambda(
            [handle,
            vertexAttributeMask = baked.vertexAttributeMask,
            vertexEncoding = baked.vertexEncoding,
            vertexData = std::move(vertexData),
            vertexBindingOffsets = std::move(vertexBindingOffsets),
            indexData = std::move(indexData),
            indexType = baked.indexType == IndexType::Uint32 ? rhi::IndexType::Uint32 : rhi::IndexType::Uint16,
            sections = std::move(sections)](FrameContext& context) mutable
            {
                context.getProxyManager().createProxy(
                    handle,
                    vertexAttributeMask,
                    vertexEncoding,
                    std::move(vertexData),
                    std::move(vertexBindingOffsets),
                    std::move(indexData),
                    indexType,
                    std::move(sections)
                );
            }
        );
    }

    void Mesh::destroyGeometryProxy(GeometryProxyHandle handle) noexcept
    {
        assert(handle.isValid());
        Context::get().getRenderFrontend().enqueueLambda(
            [handle](FrameContext& context)
            {
                context.getProxyManager().destroyProxy(handle);
            }
        );
    }

    template <> Type* Reflection::createType<Mesh::VertexPrecision>()
    {
        auto s = new TStructure<Mesh::VertexPrecision>("Mesh.VertexPrecision");
        s->addProperty("High Precision Tangent Basis", &Mesh::VertexPrecision::highPrecisionTangentBasis);
        s->addProperty("Full Precision UV", &Mesh::VertexPrecision::fullPrecisionUV);
        s->addProperty("High Precision Skin Weights", &Mesh::VertexPrecision::highPrecisionSkinWeights);
        return s;
    }

    template <> Type* Reflection::createType<Mesh::Section>()
    {
        auto s = new TStructure<Mesh::Section>("Mesh.Section");
        s->addProperty("First Index", &Mesh::Section::firstIndex);
        s->addProperty("Index Count", &Mesh::Section::indexCount);
        s->addProperty("Material Index", &Mesh::Section::materialIndex);
        return s;
    }

    template <> Type* Reflection::createType<Mesh::SourceData>()
    {
        auto s = new TStructure<Mesh::SourceData>("Mesh.SourceData");
        s->addProperty("Vertex Attributes", &Mesh::SourceData::vertexAttributes);
        s->addProperty("Vertex Precision", &Mesh::SourceData::vertexPrecision);
        s->addProperty("Data", &Mesh::SourceData::data);
        s->addProperty("Content Hash", &Mesh::SourceData::contentHash);
        return s;
    }

    template <> Type* Reflection::createType<Mesh::BakedData>()
    {
        auto s = new TStructure<Mesh::BakedData>("Mesh.BakedData");
        s->addProperty("Vertex Attribute Mask", &Mesh::BakedData::vertexAttributeMask);
        s->addProperty("Vertex Encoding", &Mesh::BakedData::vertexEncoding);
        s->addProperty("Index Type", &Mesh::BakedData::indexType);
        s->addProperty("Data", &Mesh::BakedData::data);
        return s;
    }

    template <> Type* Reflection::createType<Mesh::LOD>()
    {
        auto s = new TStructure<Mesh::LOD>("Mesh.LOD");
        s->addProperty("Vertex Count", &Mesh::LOD::vertexCount);
        s->addProperty("Index Count", &Mesh::LOD::indexCount);
        s->addProperty("Sections", &Mesh::LOD::sections);
        s->addProperty("Min Screen Percentage", &Mesh::LOD::minScreenPercentage);
        s->addProperty("Source", &Mesh::LOD::source, CopyPolicy::Shallow, PropertyFlags::Edit_Only);
        s->addProperty("Baked", &Mesh::LOD::baked, CopyPolicy::Shallow, PropertyFlags::Cook_Only);
        return s;
    }

    template <> Type* Reflection::createType<Mesh>()
    {
        auto c = new TClass<Mesh>("Mesh");
        c->addProperty("LODs", &Mesh::mLODs);
        c->addProperty("Materials", &Mesh::mMaterials);
        c->addProperty("Bounds", &Mesh::mBounds);
        return c;
    }
}
